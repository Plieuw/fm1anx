/* fm1anx: an AN1x-style virtual analog for the M-VAVE FM-1.
 * The app's half of the fm1-base contract (fm1-base, MPL-2.0: include/plat.h). fm1anx's own code is not under
 * the MPL; the platform files keep theirs.
 * plieuwski */
#pragma once
#include <stdint.h>
/* a flash erase (the settings store) in windows of ~1 ms with the sound and the keys going on between them, not one
 * 8-17 ms window with the sound silenced: that one was a click and a stalled keyboard 3 s after a knob or a voice */
#define FM1B_ERASE_SLICED 1
#include "plat.h"

#define APP_NAME "FM1ANX"
#define APP_SPLASH
void app_splash(void);
#define APP_BLOCK 128u                   /* 2.9 ms at 44.1 kHz */
#define APP_SR 44100.0f
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_BLE_AT_BOOT (!fm1anx_ble_off())
int fm1anx_ble_off(void);
#define APP_CANVAS_PX (240u * 80u)       /* drawn in bands of 80 rows at most: leaves the pool to the FX */

/* store objects (flash offsets: A/B sector pairs) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_BLE, OBJ_NOBJ };
#define APP_STORE_MAP {0xFC000u, 0xDC000u, 0xDE000u}
#define APP_FILE_OBJS {{OBJ_SETTINGS, PLAT_FK_SETTINGS, PLAT_FF_READ | PLAT_FF_WRITE, "settings"}}
int app_file_busy(void);
void app_file_changed(uint32_t obj);

/* voice memory in the data windows (plat_data): 3 voices per 4 KiB sector, the sector's tail kept erased
 * (XDATA1's update-record bytes 0xF00..0xF07) */
#define VB_SLOT     1176u                /* sizeof(an1x_voice_t) = 0x497, rounded */
#define VB_PER_SEC  3u
#define BANK_A_OFF  0x97000u             /* 128 voices: 43 sectors -> 0xC2000 */
#define BANK_A_N    128u
#define PAT_OFF     0xC2000u             /* 128 user step-SEQ patterns x 0x46 = 8960 B: 3 sectors -> 0xC5000 */
#define BANK_B_OFF  PLAT_XDATA1_LO       /* 64 voices: 22 sectors 0xE5000 -> 0xFB000 */
#define BANK_B_N    64u

/* the contract */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);

#define APP_OVERLOAD
void app_overload(void);
#define APP_SYSEX_BYTE
void app_sysex_byte(uint8_t b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
