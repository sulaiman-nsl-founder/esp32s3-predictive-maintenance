#include "pm_view.h"
#include "roundlcd.h"
#include <stdio.h>

static uint16_t col_green(void)  { return rl_rgb(56, 211, 136); }
static uint16_t col_amber(void)  { return rl_rgb(245, 178, 59); }
static uint16_t col_red(void)    { return rl_rgb(240, 78, 92); }
static uint16_t col_cyan(void)   { return rl_rgb(66, 198, 255); }

int pm_view_init(void) {
    return rl_init();
}

void pm_view_message(const char *line1, const char *line2) {
    if (!rl_ready()) return;
    rl_clear(RL_BG);
    rl_ring(1.0f, col_cyan(), RL_TRACK);
    if (line1) rl_text_c(92, 2, RL_FG, line1);
    if (line2) rl_text_c(126, 2, RL_DIM, line2);
    rl_flush();
}

void pm_view_collect(int done, int total, float mag_rms, float aud_rms) {
    if (!rl_ready()) return;
    float frac = (total > 0) ? ((float)done / (float)total) : 0.0f;
    rl_clear(RL_BG);
    rl_ring(frac, col_cyan(), RL_TRACK);
    rl_text_c(58, 2, col_cyan(), "COLLECTING");
    char buf[32];
    snprintf(buf, sizeof(buf), "%d / %d", done, total);
    rl_text_c(94, 3, RL_FG, buf);
    snprintf(buf, sizeof(buf), "RMS %.2fg", mag_rms);
    rl_text_c(142, 2, RL_DIM, buf);
    snprintf(buf, sizeof(buf), "AUD %.4f", aud_rms);
    rl_text_c(166, 2, RL_DIM, buf);
    rl_flush();
}

void pm_view_train(int epoch, int epochs, float loss) {
    if (!rl_ready()) return;
    float frac = (epochs > 0) ? ((float)epoch / (float)epochs) : 0.0f;
    rl_clear(RL_BG);
    rl_ring(frac, col_amber(), RL_TRACK);
    rl_text_c(58, 2, col_amber(), "TRAINING");
    char buf[32];
    snprintf(buf, sizeof(buf), "%d / %d", epoch, epochs);
    rl_text_c(94, 3, RL_FG, buf);
    snprintf(buf, sizeof(buf), "LOSS %.4f", loss);
    rl_text_c(144, 2, RL_FG, buf);
    rl_flush();
}

void pm_view_predict(float mse, float warn, float crit, ad_status_t status,
                     float mag_rms, float dom_hz, float aud_rms,
                     bool mpu_ok, bool mic_ok, bool wifi_ok) {
    if (!rl_ready()) return;
    uint16_t st_col = RL_DIM;
    const char *st_str = "UNTRAINED";
    if (status == AD_STATUS_NORMAL) {
        st_col = col_green(); st_str = "NORMAL";
    } else if (status == AD_STATUS_WARNING) {
        st_col = col_amber(); st_str = "WARNING";
    } else if (status == AD_STATUS_CRITICAL) {
        st_col = col_red(); st_str = "CRITICAL";
    }

    float frac = (crit > 1e-4f) ? (mse / crit) : 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    if (frac < 0.0f) frac = 0.0f;

    rl_clear(RL_BG);
    rl_ring(status == AD_STATUS_UNTRAINED ? 1.0f : frac, st_col, RL_TRACK);

    // Top status badge
    rl_text_c(44, 2, st_col, st_str);

    // MSE value
    char buf[32];
    snprintf(buf, sizeof(buf), "MSE %.3f", mse);
    rl_text_c(78, 2, RL_FG, buf);

    // Threshold bar
    int bar_x = 40, bar_y = 104, bar_w = 160, bar_h = 10;
    rl_rect(bar_x, bar_y, bar_w, bar_h, RL_TRACK);
    int fill_w = (int)(frac * (float)bar_w);
    if (fill_w > 0) rl_rect(bar_x, bar_y, fill_w, bar_h, st_col);
    int warn_x = bar_x + (int)(((crit > 1e-4f) ? (warn / crit) : 0.5f) * (float)bar_w);
    if (warn_x > bar_x && warn_x < bar_x + bar_w) {
        rl_rect(warn_x, bar_y - 2, 2, bar_h + 4, RL_FG);
    }

    // Vibration + Acoustic readouts
    snprintf(buf, sizeof(buf), "VIB %.2fg %.0fHz", mag_rms, dom_hz);
    rl_text_c(130, 2, RL_FG, buf);

    snprintf(buf, sizeof(buf), "MIC %.4f", aud_rms);
    rl_text_c(156, 2, RL_DIM, buf);

    // Bottom hardware indicators
    snprintf(buf, sizeof(buf), "M:%d A:%d W:%d", mpu_ok ? 1 : 0, mic_ok ? 1 : 0, wifi_ok ? 1 : 0);
    rl_text_c(184, 2, RL_DIM, buf);

    rl_flush();
}
