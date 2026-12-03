#include "storage.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdlib.h>
#include <string.h>

static const char *TAG = "storage";
#define NVS_NS         "pm_ai"
#define KEY_MODEL      "ad_model"
#define KEY_NET_CFG    "net_cfg"

esp_err_t storage_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    return err;
}

esp_err_t storage_save_model(const anomaly_detector_t *ad) {
    size_t sz = ad_blob_size(ad);
    void *buf = malloc(sz);
    if (!buf) return ESP_ERR_NO_MEM;
    ad_save(ad, buf, sz);

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        err = nvs_set_blob(h, KEY_MODEL, buf, sz);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
    }
    free(buf);
    if (err == ESP_OK) ESP_LOGI(TAG, "Saved model blob (%u bytes) to NVS", (unsigned)sz);
    return err;
}

esp_err_t storage_load_model(anomaly_detector_t *ad) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;

    size_t sz = 0;
    err = nvs_get_blob(h, KEY_MODEL, NULL, &sz);
    if (err != ESP_OK || sz == 0) {
        nvs_close(h);
        return (err == ESP_OK) ? ESP_ERR_NOT_FOUND : err;
    }

    void *buf = malloc(sz);
    if (!buf) {
        nvs_close(h);
        return ESP_ERR_NO_MEM;
    }
    err = nvs_get_blob(h, KEY_MODEL, buf, &sz);
    nvs_close(h);

    if (err == ESP_OK) {
        int rc = ad_load(ad, buf, sz);
        if (rc != 0) {
            ESP_LOGE(TAG, "ad_load failed rc=%d", rc);
            err = ESP_ERR_INVALID_RESPONSE;
        } else {
            ESP_LOGI(TAG, "Loaded model from NVS (epochs=%d warn=%.4f crit=%.4f)",
                     ad->epochs_trained, ad->warn_thresh, ad->crit_thresh);
        }
    }
    free(buf);
    return err;
}

esp_err_t storage_save_net_cfg(const app_net_cfg_t *cfg) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, KEY_NET_CFG, cfg, sizeof(*cfg));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t storage_load_net_cfg(app_net_cfg_t *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    strncpy(cfg->wifi_ssid, "Nsl", sizeof(cfg->wifi_ssid) - 1);
    strncpy(cfg->wifi_pass, "12345678", sizeof(cfg->wifi_pass) - 1);
    strncpy(cfg->mqtt_uri, "mqtts://mqtt.ckdigital.in:8883", sizeof(cfg->mqtt_uri) - 1);
    strncpy(cfg->mqtt_user, "mqttuser", sizeof(cfg->mqtt_user) - 1);
    strncpy(cfg->mqtt_pass, "JNwl3Tayr581", sizeof(cfg->mqtt_pass) - 1);

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return ESP_OK; // use defaults

    size_t sz = sizeof(*cfg);
    app_net_cfg_t tmp;
    if (nvs_get_blob(h, KEY_NET_CFG, &tmp, &sz) == ESP_OK && sz == sizeof(*cfg)) {
        *cfg = tmp;
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t storage_save_cert(const char *key, const char *pem) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, key, pem);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t storage_load_cert(const char *key, char **out_pem) {
    *out_pem = NULL;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t sz = 0;
    err = nvs_get_str(h, key, NULL, &sz);
    if (err == ESP_OK && sz > 1) {
        char *buf = (char *)malloc(sz);
        if (!buf) {
            nvs_close(h);
            return ESP_ERR_NO_MEM;
        }
        err = nvs_get_str(h, key, buf, &sz);
        if (err == ESP_OK) *out_pem = buf;
        else free(buf);
    }
    nvs_close(h);
    return err;
}
