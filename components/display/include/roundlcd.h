// roundlcd: a 240x240 RGB565 framebuffer for a GC9A01 round SPI display,
// plus the few drawing helpers the demos need (rectangles, a 5x7 font,
// a progress ring around the edge).
//
// Pins are set under `idf.py menuconfig` -> "Round display (GC9A01 240x240)".
// If the display is disabled or fails to start, rl_ready() is false and
// callers should skip drawing.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RL_W 172
#define RL_H 320

// RGB565, byte-swapped because the panel takes the high byte first
static inline uint16_t rl_rgb(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t c = (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
    return (uint16_t)((c >> 8) | (c << 8));
}

// same palette as tools/render_training.py
#define RL_BG    rl_rgb(14, 16, 22)
#define RL_FG    rl_rgb(235, 237, 242)
#define RL_DIM   rl_rgb(140, 146, 160)
#define RL_TRACK rl_rgb(40, 44, 54)

int       rl_init(void);          // 0 on success
bool      rl_ready(void);
uint16_t *rl_fb(void);            // RL_W * RL_H pixels
void      rl_flush(void);         // send the framebuffer, returns when it is on the panel

uint16_t rl_mix(uint16_t a, uint16_t b, int t);   // t = 0..255, 0 = a, 255 = b
void rl_clear(uint16_t col);
void rl_rect(int x, int y, int w, int h, uint16_t col);
int  rl_text_w(const char *s, int scale);          // 6*scale per char, minus the last gap
void rl_text(int x, int y, int scale, uint16_t col, const char *s);
void rl_text_c(int y, int scale, uint16_t col, const char *s);   // centred horizontally
void rl_text_r(int x_right, int y, int scale, uint16_t col, const char *s);
// ring around the edge, filled clockwise from 12 o'clock
void rl_ring(float frac, uint16_t on, uint16_t off);

// provided by roundlcd_hw.c (or a host stub)
int       rl_hw_init(void);
uint16_t *rl_hw_alloc(void);
void      rl_hw_flush(const uint16_t *fb);
void      rl_hw_set_madctl(uint8_t val);

#ifdef __cplusplus
}
#endif
