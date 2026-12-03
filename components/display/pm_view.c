#include "pm_view.h"
#include "roundlcd.h"
#include <stdio.h>

static uint16_t col_bg(void)     { return rl_rgb(10, 13, 20); }
static uint16_t col_card(void)   { return rl_rgb(22, 28, 40); }
static uint16_t col_border(void) { return rl_rgb(44, 54, 74); }
static uint16_t col_green(void)  { return rl_rgb(46, 213, 115); }
static uint16_t col_amber(void)  { return rl_rgb(255, 165, 2); }
static uint16_t col_red(void)    { return rl_rgb(255, 71, 87); }
static uint16_t col_cyan(void)   { return rl_rgb(30, 144, 255); }
static uint16_t col_slate(void)  { return rl_rgb(55, 66, 88); }
static uint16_t col_gray(void)   { return rl_rgb(140, 152, 174); }

#define SPARK_N 28
static float s_spark[SPARK_N] = {0};
static int   s_spark_pos = 0;

static void draw_card(int x, int y, int w, int h) {
    rl_rect(x, y, w, h, col_border());
    rl_rect(x + 1, y + 1, w - 2, h - 2, col_card());
}

static void draw_button(int x, int y, int w, int h, uint16_t bg, uint16_t fg, const char *label) {
    rl_rect(x, y, w, h, col_border());
    rl_rect(x + 1, y + 1, w - 2, h - 2, bg);
    int tw = rl_text_w(label, 2);
    int tx = x + (w - tw) / 2;
    int ty = y + (h - 14) / 2;
    rl_text(tx, ty, 2, fg, label);
}

static void draw_dot(int x, int y, bool ok, const char *tag) {
    rl_rect(x, y + 1, 6, 6, ok ? col_green() : col_red());
    rl_text(x + 9, y, 1, ok ? RL_FG : col_gray(), tag);
}

static void draw_controls(bool busy) {
    if (busy) {
        draw_button(8, 236, 156, 34, col_red(), RL_FG, "CANCEL");
    } else {
        draw_button(8, 236, 156, 34, col_cyan(), RL_FG, "LEARN");
    }
    draw_button(8, 276, 156, 34, col_slate(), RL_FG, "RESET");
}

int pm_view_init(void) {
    return rl_init();
}

void pm_view_message(const char *line1, const char *line2) {
    if (!rl_ready()) return;
    rl_clear(col_bg());
    rl_rect(8, 10, 156, 38, col_cyan());
    rl_text_c(22, 2, RL_FG, "PM-AI");
    draw_card(8, 58, 156, 166);
    if (line1) rl_text_c(110, 2, RL_FG, line1);
    if (line2) rl_text_c(142, 2, col_gray(), line2);
    draw_controls(false);
    rl_flush();
}

void pm_view_collect(int done, int total, float mag_rms, float aud_rms) {
    if (!rl_ready()) return;
    float frac = (total > 0) ? ((float)done / (float)total) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    rl_clear(col_bg());
    rl_rect(8, 10, 156, 38, col_cyan());
    rl_text_c(22, 2, RL_FG, "STEP 1: SCAN");

    draw_card(8, 56, 156, 94);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d/%d", done, total);
    rl_text_c(68, 3, RL_FG, buf);

    rl_rect(18, 106, 136, 14, col_bg());
    int fw = (int)(frac * 136.0f);
    if (fw > 0) rl_rect(18, 106, fw, 14, col_cyan());
    rl_text_c(128, 1, col_gray(), "KEEP MOTOR STEADY");

    draw_card(8, 158, 156, 70);
    snprintf(buf, sizeof(buf), "VIB %.2fg", mag_rms);
    rl_text(18, 170, 2, RL_FG, buf);
    snprintf(buf, sizeof(buf), "MIC %.4f", aud_rms);
    rl_text(18, 196, 2, col_gray(), buf);

    draw_controls(true);
    rl_flush();
}

void pm_view_train(int epoch, int epochs, float loss) {
    if (!rl_ready()) return;
    float frac = (epochs > 0) ? ((float)epoch / (float)epochs) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    rl_clear(col_bg());
    rl_rect(8, 10, 156, 38, col_amber());
    rl_text_c(22, 2, col_bg(), "STEP 2: TRAIN");

    draw_card(8, 56, 156, 172);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d/%d", epoch, epochs);
    rl_text_c(72, 3, RL_FG, buf);

    rl_rect(18, 112, 136, 14, col_bg());
    int fw = (int)(frac * 136.0f);
    if (fw > 0) rl_rect(18, 112, fw, 14, col_amber());

    snprintf(buf, sizeof(buf), "LOSS %.3f", loss);
    rl_text_c(146, 2, RL_FG, buf);
    rl_text_c(184, 1, col_gray(), "LEARNING ON CHIP...");

    draw_controls(true);
    rl_flush();
}

void pm_view_predict(float mse, float warn, float crit, ad_status_t status,
                     float mag_rms, float dom_hz, float aud_rms,
                     bool mpu_ok, bool mic_ok, bool wifi_ok) {
    if (!rl_ready()) return;

    uint16_t st_col = col_slate();
    uint16_t txt_col = RL_FG;
    const char *st_str = "TAP LEARN";
    if (status == AD_STATUS_NORMAL) {
        st_col = col_green(); txt_col = col_bg(); st_str = "HEALTHY";
    } else if (status == AD_STATUS_WARNING) {
        st_col = col_amber(); txt_col = col_bg(); st_str = "WARNING";
    } else if (status == AD_STATUS_CRITICAL) {
        st_col = col_red(); txt_col = RL_FG; st_str = "FAULT!";
    } else if (status == AD_STATUS_IDLE) {
        st_col = col_slate(); txt_col = RL_FG; st_str = "MOTOR OFF";
    }

    float frac = (crit > 1e-4f) ? (mse / crit) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    if (frac < 0.0f) frac = 0.0f;

    s_spark[s_spark_pos] = frac;
    s_spark_pos = (s_spark_pos + 1) % SPARK_N;

    rl_clear(col_bg());

    // 1. Status Header
    rl_rect(8, 8, 156, 38, st_col);
    rl_text_c(20, 2, txt_col, st_str);

    // 2. Health / Sparkline Card
    draw_card(8, 52, 156, 86);
    char buf[32];
    if (status == AD_STATUS_UNTRAINED) {
        rl_text_c(64, 2, RL_FG, "NO MODEL");
        rl_text_c(92, 1, col_gray(), "TAP LEARN BELOW");
        rl_text_c(110, 1, col_gray(), "TO SCAN BASELINE");
    } else if (status == AD_STATUS_IDLE) {
        rl_text_c(68, 2, col_gray(), "STANDBY");
        rl_text_c(98, 1, col_gray(), "WAITING FOR");
        rl_text_c(114, 1, col_gray(), "MOTOR TO RUN");
    } else {
        int health = (int)((1.0f - frac) * 100.0f);
        if (health < 0) health = 0;
        snprintf(buf, sizeof(buf), "HLTH %d%%", health);
        rl_text(16, 60, 2, RL_FG, buf);

        snprintf(buf, sizeof(buf), "%.2f", mse);
        rl_text_r(154, 64, 1, col_gray(), buf);

        // Sparkline bars (28 bars, 4px wide, 1px gap = 140px)
        int sx0 = 16, sy_bot = 114, max_h = 30;
        for (int i = 0; i < SPARK_N; i++) {
            float v = s_spark[(s_spark_pos + i) % SPARK_N];
            int bh = (int)(v * (float)max_h);
            if (bh < 2) bh = 2;
            uint16_t bc = col_green();
            if (crit > 1e-4f && v >= (warn / crit)) bc = col_amber();
            if (v >= 0.95f) bc = col_red();
            rl_rect(sx0 + i * 5, sy_bot - bh, 4, bh, bc);
        }

        // Threshold bar
        rl_rect(16, 120, 140, 8, col_bg());
        int fw = (int)(frac * 140.0f);
        if (fw > 0) rl_rect(16, 120, fw, 8, st_col);
    }

    // 3. Sensor Card
    draw_card(8, 144, 156, 84);
    snprintf(buf, sizeof(buf), "%.2fg", mag_rms);
    rl_text(18, 154, 2, RL_FG, buf);
    snprintf(buf, sizeof(buf), "%.0fHz", dom_hz);
    rl_text_r(154, 154, 2, col_cyan(), buf);

    snprintf(buf, sizeof(buf), "MIC %.4f", aud_rms);
    rl_text(18, 180, 2, col_gray(), buf);

    draw_dot(18,  208, mpu_ok,  "MPU");
    draw_dot(68,  208, mic_ok,  "MIC");
    draw_dot(118, 208, wifi_ok, "NET");

    // 4. Easy full-width Touch Buttons
    draw_controls(false);
    rl_flush();
}

int pm_view_hit_test(uint16_t x, uint16_t y) {
    (void)x; // full-width stacked buttons work reliably regardless of horizontal touch orientation
    if (y >= 232 && y <= 272) return PM_BTN_LEARN;
    if (y >= 274 && y <= 316) return PM_BTN_RESET;
    return PM_BTN_NONE;
}
