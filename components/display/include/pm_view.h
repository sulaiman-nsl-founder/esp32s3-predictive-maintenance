#pragma once
#include <stdbool.h>
#include "anomaly_detector.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PM_BTN_NONE    0
#define PM_BTN_COLLECT 1
#define PM_BTN_TRAIN   2
#define PM_BTN_SAVE    3

int  pm_view_init(void);
void pm_view_message(const char *line1, const char *line2);
void pm_view_collect(int done, int total, float mag_rms, float aud_rms);
void pm_view_train(int epoch, int epochs, float loss);
void pm_view_predict(float mse, float warn, float crit, ad_status_t status,
                     float mag_rms, float dom_hz, float aud_rms,
                     bool mpu_ok, bool mic_ok, bool wifi_ok);
int  pm_view_hit_test(uint16_t x, uint16_t y);

#ifdef __cplusplus
}
#endif
