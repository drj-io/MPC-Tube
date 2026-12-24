/* How one pad's video looks. Shared by the plugin (which saves it) and the stage (which draws it). C and C++. */
#pragma once
#include <stdint.h>

enum { FIT_FILL = 0, FIT_WHOLE = 1 };
enum { BEHIND_COLOR = 0, BEHIND_MPC = 1 };
enum { KEY_OFF = 0, KEY_COLOR = 1, KEY_LUMA = 2 };  /* chroma key: one color goes. luma key: only a range of brightness stays */
struct look {                    /* left, right, up and down are as you see them on the MPC */
    uint8_t flip_x, flip_y, invert, fit;
    uint8_t color;               /* 0 black and white, 100 as filmed, 200 strong */
    uint8_t dark;                /* After Dark, 0 to 100 */
    uint8_t key, key_amount, key_soft; /* KEY_..., 0 to 100, 0 to 100 */
    uint8_t behind;
    uint16_t zoom;               /* 100 to 400 % */
    int8_t pos_x, pos_y;         /* -100 to 100 */
    uint8_t key_low, key_high;   /* KEY_LUMA: the brightness that stays, 0 black to 100 white. low above high: what's between them goes */
    uint32_t key_rgb, behind_rgb;
};
