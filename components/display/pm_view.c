#include "pm_view.h"
#include "roundlcd.h"
#include <stdio.h>

static uint16_t col_bg(void)     { return rl_rgb(11, 14, 20); }
static uint16_t col_card(void)   { return rl_rgb(24, 30, 42); }
static uint16_t col_border(void) { return rl_rgb(48, 58, 78); }
static uint16_t col_green(void)  { return rl_rgb(46, 204, 113); }
static uint16_t col_amber(void)  { return rl_rgb(245, 178, 59); }
static uint16_t col_red(void)    { return rl_rgb(235, 77, 92); }
static uint16_t col_cyan(void)   { return rl_rgb(56, 189, 248); }
static uint16_t col_blue(void)   { return rl_rgb(37, 99, 235); }
static uint16_t col_gray(void)   { return rl_rgb(130, 140, 160); }

static void draw_button(int x, int y, int w, int h, uint16_t bg, const char *label) {
    rl_rect(x, y, w, h, bg);
    int tw = rl_text_w(label, 2);
    int tx = x + (w - tw) / 2;
    int ty = y + (h - 14) / 2;
    rl_text(tx, ty, 2, RL_FG, label);
}

static void draw_touch_bar(void) {
    draw_button(8,  238, 156, 32, col_blue(),  "COLLECT");
    draw_button(8,  278, 74,  32, col_amber(), "TRAIN");
    draw_button(90, 278, 74,  32, col_card(),  "SAVE");
}

int pm_view_init(void) {
    return rl_init();
}

void pm_view_message(const char *line1, const char *line2) {
    if (!rl_ready()) return;
    rl_clear(col_bg());
    rl_rect(8, 16, 156, 44, col_card());
    rl_text_c(28, 2, col_cyan(), "PM-AI");
    if (line1) rl_text_c(110, 2, RL_FG, line1);
    if (line2) rl_text_c(140, 2, col_gray(), line2);
    draw_touch_bar();
    rl_flush();
}

void pm_view_collect(int done, int total, float mag_rms, float aud_rms) {
    if (!rl_ready()) return;
    float frac = (total > 0) ? ((float)done / (float)total) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    rl_clear(col_bg());
    rl_rect(8, 10, 156, 36, col_cyan());
    rl_text_c(21, 2, col_bg(), "COLLECTING");

    rl_rect(8, 56, 156, 92, col_card());
    char buf[32];
    snprintf(buf, sizeof(buf), "%d / %d", done, total);
    rl_text_c(72, 3, RL_FG, buf);

    rl_rect(18, 114, 136, 14, RL_TRACK);
    int fw = (int)(frac * 136.0f);
    if (fw > 0) rl_rect(18, 114, fw, 14, col_cyan());

    rl_rect(8, 158, 156, 70, col_card());
    snprintf(buf, sizeof(buf), "VIB %.2fg", mag_rms);
    rl_text(18, 170, 2, RL_FG, buf);
    snprintf(buf, sizeof(buf), "MIC %.4f", aud_rms);
    rl_text(18, 196, 2, col_gray(), buf);

    draw_touch_bar();
    rl_flush();
}

void pm_view_train(int epoch, int epochs, float loss) {
    if (!rl_ready()) return;
    float frac = (epochs > 0) ? ((float)epoch / (float)epochs) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;

    rl_clear(col_bg());
    rl_rect(8, 10, 156, 36, col_amber());
    rl_text_c(21, 2, col_bg(), "TRAINING");

    rl_rect(8, 56, 156, 100, col_card());
    char buf[32];
    snprintf(buf, sizeof(buf), "%d / %d", epoch, epochs);
    rl_text_c(70, 3, RL_FG, buf);

    rl_rect(18, 112, 136, 14, RL_TRACK);
    int fw = (int)(frac * 136.0f);
    if (fw > 0) rl_rect(18, 112, fw, 14, col_amber());

    snprintf(buf, sizeof(buf), "LOSS %.3f", loss);
    rl_text_c(174, 2, RL_FG, buf);

    draw_touch_bar();
    rl_flush();
}

void pm_view_predict(float mse, float warn, float crit, ad_status_t status,
                     float mag_rms, float dom_hz, float aud_rms,
                     bool mpu_ok, bool mic_ok, bool wifi_ok) {
    if (!rl_ready()) return;
    uint16_t st_col = col_border();
    uint16_t txt_col = RL_FG;
    const char *st_str = "UNTRAINED";
    if (status == AD_STATUS_NORMAL) {
        st_col = col_green(); txt_col = col_bg(); st_str = "NORMAL";
    } else if (status == AD_STATUS_WARNING) {
        st_col = col_amber(); txt_col = col_bg(); st_str = "WARNING";
    } else if (status == AD_STATUS_CRITICAL) {
        st_col = col_red(); txt_col = RL_FG; st_str = "CRITICAL";
    }

    float frac = (crit > 1e-4f) ? (mse / crit) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    if (frac < 0.0f) frac = 0.0f;

    rl_clear(col_bg());

    // 1. Top status badge
    rl_rect(8, 8, 156, 36, st_col);
    rl_text_c(19, 2, txt_col, st_str);

    // 2. MSE Score Card
    rl_rect(8, 52, 156, 72, col_card());
    char buf[32];
    snprintf(buf, sizeof(buf), "MSE %.3f", mse);
    rl_text_c(62, 2, RL_FG, buf);

    rl_rect(18, 88, 136, 12, RL_TRACK);
    int fw = (int)(frac * 136.0f);
    if (fw > 0) rl_rect(18, 88, fw, 12, st_col);
    int wx = 18 + (int)(((crit > 1e-4f) ? (warn / crit) : 0.5f) * 136.0f);
    if (wx > 18 && wx < 154) rl_rect(wx, 85, 2, 18, RL_FG);

    snprintf(buf, sizeof(buf), "W:%.2f C:%.2f", warn, crit);
    rl_text_c(108, 1, col_gray(), buf);

    // 3. Vibration & Audio Card
    rl_rect(8, 132, 156, 96, col_card());
    snprintf(buf, sizeof(buf), "VIB %.2fg", mag_rms);
    rl_text(18, 142, 2, RL_FG, buf);
    snprintf(buf, sizeof(buf), "DOM %.0fHz", dom_hz);
    rl_text(18, 166, 2, col_cyan(), buf);
    snprintf(buf, sizeof(buf), "MIC %.4f", aud_rms);
    rl_text(18, 190, 2, col_gray(), buf);

    snprintf(buf, sizeof(buf), "MPU:%d MIC:%d WIFI:%d", mpu_ok ? 1 : 0, mic_ok ? 1 : 0, wifi_ok ? 1 : 0);
    rl_text_c(214, 1, col_gray(), buf);

    // 4. Touch buttons
    draw_touch_bar();
    rl_flush();
}

int pm_view_hit_test(uint16_t x, uint16_t y) {
    if (x >= 8 && x <= 164 && y >= 238 && y <= 270) return PM_BTN_COLLECT;
    if (x >= 8 && x <= 82  && y >= 278 && y <= 310) return PM_BTN_TRAIN;
    if (x >= 90 && x <= 164 && y >= 278 && y <= 310) return PM_BTN_SAVE;
    return PM_BTN_NONE;
}
