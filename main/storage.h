#pragma once
#include "esp_err.h"
#include "anomaly_detector.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];
    char mqtt_uri[128];
    char mqtt_user[64];
    char mqtt_pass[64];
} app_net_cfg_t;

esp_err_t storage_init(void);
esp_err_t storage_save_model(const anomaly_detector_t *ad);
esp_err_t storage_load_model(anomaly_detector_t *ad);
esp_err_t storage_save_net_cfg(const app_net_cfg_t *cfg);
esp_err_t storage_load_net_cfg(app_net_cfg_t *cfg);
esp_err_t storage_save_cert(const char *key, const char *pem);
esp_err_t storage_load_cert(const char *key, char **out_pem);

#ifdef __cplusplus
}
#endif
