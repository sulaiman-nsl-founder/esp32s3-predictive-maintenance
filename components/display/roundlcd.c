// Drawing on the framebuffer. Plain C, no ESP-IDF, so it can be previewed on a laptop.
#include "roundlcd.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static uint16_t *s_fb;
static bool s_ready;

// ring pixels and their angle (0..65535 = one turn clockwise from 12 o'clock), built once
#define RING_IN  112.0f
#define RING_OUT 119.0f
static uint16_t *s_ring_idx, *s_ring_ang;
static int s_ring_n;

static void build_ring(void) {
    const float c = (RL_W - 1) / 2.0f;
    int n = 0;
    for (int pass = 0; pass < 2; pass++) {
        n = 0;
        for (int y = 0; y < RL_H; y++)
            for (int x = 0; x < RL_W; x++) {
                float dx = x - c, dy = y - c, r2 = dx * dx + dy * dy;
                if (r2 < RING_IN * RING_IN || r2 > RING_OUT * RING_OUT) continue;
                if (pass) {
                    float a = atan2f(dx, -dy);
                    if (a < 0) a += 6.2831853f;
                    s_ring_idx[n] = (uint16_t)(y * RL_W + x);
                    s_ring_ang[n] = (uint16_t)(a * (65535.0f / 6.2831853f));
                }
                n++;
            }
        if (!pass) {
            s_ring_idx = malloc(n * sizeof(uint16_t));
            s_ring_ang = malloc(n * sizeof(uint16_t));
            if (!s_ring_idx || !s_ring_ang) { s_ring_n = 0; return; }
        }
    }
    s_ring_n = n;
}

int rl_init(void) {
    if (s_ready) return 0;
    s_fb = rl_hw_alloc();
    if (!s_fb) return -1;
    build_ring();
    if (rl_hw_init()) return -1;
    s_ready = true;
    rl_clear(RL_BG);
    rl_flush();
    return 0;
}

bool rl_ready(void) { return s_ready; }
uint16_t *rl_fb(void) { return s_fb; }
void rl_flush(void) { if (s_ready) rl_hw_flush(s_fb); }

uint16_t rl_mix(uint16_t a, uint16_t b, int t) {
    a = (uint16_t)((a >> 8) | (a << 8));
    b = (uint16_t)((b >> 8) | (b << 8));
    int r = ((a >> 11) * (255 - t) + (b >> 11) * t) / 255;
    int g = (((a >> 5) & 63) * (255 - t) + ((b >> 5) & 63) * t) / 255;
    int bl = ((a & 31) * (255 - t) + (b & 31) * t) / 255;
    uint16_t c = (uint16_t)((r << 11) | (g << 5) | bl);
    return (uint16_t)((c >> 8) | (c << 8));
}

void rl_clear(uint16_t col) {
    for (int i = 0; i < RL_W * RL_H; i++) s_fb[i] = col;
}

void rl_rect(int x, int y, int w, int h, uint16_t col) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > RL_W) w = RL_W - x;
    if (y + h > RL_H) h = RL_H - y;
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) s_fb[j * RL_W + i] = col;
}

void rl_ring(float frac, uint16_t on, uint16_t off) {
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    const uint32_t lim = (uint32_t)(frac * 65535.0f);
    for (int i = 0; i < s_ring_n; i++) s_fb[s_ring_idx[i]] = s_ring_ang[i] <= lim && frac > 0 ? on : off;
}

// ---------------------------------------------------------------- 5x7 font
typedef struct { char c; const char *rows[7]; } glyph_t;
static const glyph_t font[] = {
    {' ', {"     ", "     ", "     ", "     ", "     ", "     ", "     "}},
    {'0', {" ### ", "#   #", "#  ##", "# # #", "##  #", "#   #", " ### "}},
    {'1', {"  #  ", " ##  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'2', {" ### ", "#   #", "    #", "   # ", "  #  ", " #   ", "#####"}},
    {'3', {"#####", "   # ", "  #  ", "   # ", "    #", "#   #", " ### "}},
    {'4', {"   # ", "  ## ", " # # ", "#  # ", "#####", "   # ", "   # "}},
    {'5', {"#####", "#    ", "#### ", "    #", "    #", "#   #", " ### "}},
    {'6', {"  ## ", " #   ", "#    ", "#### ", "#   #", "#   #", " ### "}},
    {'7', {"#####", "    #", "   # ", "  #  ", " #   ", " #   ", " #   "}},
    {'8', {" ### ", "#   #", "#   #", " ### ", "#   #", "#   #", " ### "}},
    {'9', {" ### ", "#   #", "#   #", " ####", "    #", "   # ", " ##  "}},
    {'A', {" ### ", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'B', {"#### ", "#   #", "#   #", "#### ", "#   #", "#   #", "#### "}},
    {'C', {" ### ", "#   #", "#    ", "#    ", "#    ", "#   #", " ### "}},
    {'D', {"#### ", "#   #", "#   #", "#   #", "#   #", "#   #", "#### "}},
    {'E', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#####"}},
    {'F', {"#####", "#    ", "#    ", "#### ", "#    ", "#    ", "#    "}},
    {'G', {" ### ", "#   #", "#    ", "# ###", "#   #", "#   #", " ####"}},
    {'H', {"#   #", "#   #", "#   #", "#####", "#   #", "#   #", "#   #"}},
    {'I', {" ### ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", " ### "}},
    {'J', {"  ###", "   # ", "   # ", "   # ", "   # ", "#  # ", " ##  "}},
    {'K', {"#   #", "#  # ", "# #  ", "##   ", "# #  ", "#  # ", "#   #"}},
    {'L', {"#    ", "#    ", "#    ", "#    ", "#    ", "#    ", "#####"}},
    {'M', {"#   #", "## ##", "# # #", "# # #", "#   #", "#   #", "#   #"}},
    {'N', {"#   #", "##  #", "# # #", "#  ##", "#   #", "#   #", "#   #"}},
    {'O', {" ### ", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'P', {"#### ", "#   #", "#   #", "#### ", "#    ", "#    ", "#    "}},
    {'Q', {" ### ", "#   #", "#   #", "#   #", "# # #", "#  # ", " ## #"}},
    {'R', {"#### ", "#   #", "#   #", "#### ", "# #  ", "#  # ", "#   #"}},
    {'S', {" ####", "#    ", "#    ", " ### ", "    #", "    #", "#### "}},
    {'T', {"#####", "  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'U', {"#   #", "#   #", "#   #", "#   #", "#   #", "#   #", " ### "}},
    {'V', {"#   #", "#   #", "#   #", "#   #", "#   #", " # # ", "  #  "}},
    {'W', {"#   #", "#   #", "#   #", "# # #", "# # #", "# # #", " # # "}},
    {'X', {"#   #", "#   #", " # # ", "  #  ", " # # ", "#   #", "#   #"}},
    {'Y', {"#   #", "#   #", " # # ", "  #  ", "  #  ", "  #  ", "  #  "}},
    {'Z', {"#####", "    #", "   # ", "  #  ", " #   ", "#    ", "#####"}},
    {'%', {"##   ", "##  #", "   # ", "  #  ", " #   ", "#  ##", "   ##"}},
    {'.', {"     ", "     ", "     ", "     ", "     ", " ##  ", " ##  "}},
    {',', {"     ", "     ", "     ", "     ", " ##  ", "  #  ", " #   "}},
    {'-', {"     ", "     ", "     ", "#####", "     ", "     ", "     "}},
    {'+', {"     ", "  #  ", "  #  ", "#####", "  #  ", "  #  ", "     "}},
    {'/', {"     ", "    #", "   # ", "  #  ", " #   ", "#    ", "     "}},
    {'_', {"     ", "     ", "     ", "     ", "     ", "     ", "#####"}},
    {':', {"     ", " ##  ", " ##  ", "     ", " ##  ", " ##  ", "     "}},
    {'!', {"  #  ", "  #  ", "  #  ", "  #  ", "  #  ", "     ", "  #  "}},
    {'?', {" ### ", "#   #", "    #", "   # ", "  #  ", "     ", "  #  "}},
    {'\'', {"  #  ", "  #  ", " #   ", "     ", "     ", "     ", "     "}},
};

static const glyph_t *find_glyph(char c) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    for (size_t i = 0; i < sizeof font / sizeof font[0]; i++)
        if (font[i].c == c) return &font[i];
    return &font[0];
}

int rl_text_w(const char *s, int scale) {
    int n = (int)strlen(s);
    return n ? n * 6 * scale - scale : 0;
}

void rl_text(int x, int y, int scale, uint16_t col, const char *s) {
    for (; *s; s++, x += 6 * scale) {
        const glyph_t *g = find_glyph(*s);
        for (int r = 0; r < 7; r++)
            for (int c = 0; c < 5; c++)
                if (g->rows[r][c] == '#') rl_rect(x + c * scale, y + r * scale, scale, scale, col);
    }
}

void rl_text_c(int y, int scale, uint16_t col, const char *s) {
    rl_text((RL_W - rl_text_w(s, scale)) / 2, y, scale, col, s);
}

void rl_text_r(int x_right, int y, int scale, uint16_t col, const char *s) {
    rl_text(x_right - rl_text_w(s, scale), y, scale, col, s);
}
