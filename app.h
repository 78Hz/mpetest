/* SPDX-License-Identifier: MPL-2.0 */
/* MPETEST: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "MPETEST"
#define APP_SPLASH_RGB RGB(150, 225, 255)
#define APP_BLOCK 128u                   /* 2.9 ms at 44.1 kHz: MIDI is read once a block */
#define APP_TOUCH                        /* velocity and pressure from the FM-1's own keys */

/* the store: only the platform's own panel calibration. MPETEST saves nothing, so the settings and user sounds of
 * the firmware you had before stay where they are */
enum { OBJ_PANEL, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u}

void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
