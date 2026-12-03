#pragma once
#include "storage.h"
#include "anomaly_detector.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

void comms_init(const app_net_cfg_t *cfg);
bool comms_wifi_connected(void);
bool comms_mqtt_connected(void);
void comms_publish_telemetry(float mse, ad_status_t status,
                             float rms_mag, float peak_mag, float dom_freq_hz, float aud_rms);
void comms_start_ota(const char *url);

#ifdef __cplusplus
}
#endif
