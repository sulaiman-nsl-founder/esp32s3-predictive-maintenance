#include "comms.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "mqtt_client.h"
#include "esp_http_client.h"
#include "esp_https_ota.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "comms";
static bool s_wifi_up = false;
static bool s_mqtt_up = false;
static esp_mqtt_client_handle_t s_mqtt = NULL;
static char s_device_id[20] = "esp32s3";
static char s_mqtt_uri[128] = {0};
static char s_mqtt_user[64] = {0};
static char s_mqtt_pass[64] = {0};
static char *s_ca_pem = NULL;
static char *s_cert_pem = NULL;
static char *s_key_pem = NULL;

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *data) {
    (void)arg; (void)base;
    if (event_id == MQTT_EVENT_CONNECTED) {
        s_mqtt_up = true;
        ESP_LOGI(TAG, "MQTT connected to %s", s_mqtt_uri);
    } else if (event_id == MQTT_EVENT_DISCONNECTED) {
        s_mqtt_up = false;
    } else if (event_id == MQTT_EVENT_ERROR) {
        esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;
        ESP_LOGW(TAG, "MQTT error type=%d", ev->error_handle->error_type);
    }
}

static void start_mqtt(void) {
    if (s_mqtt || s_mqtt_uri[0] == '\0') return;

    if (!s_ca_pem)   storage_load_cert("m_ca",   &s_ca_pem);
    if (!s_cert_pem) storage_load_cert("m_cert", &s_cert_pem);
    if (!s_key_pem)  storage_load_cert("m_key",  &s_key_pem);

    if (strncmp(s_mqtt_uri, "mqtts://", 8) == 0 && !s_ca_pem) {
        ESP_LOGW(TAG, "mqtts:// configured but m_ca not uploaded to NVS yet; run tools/upload_certs.py");
        return;
    }

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = s_mqtt_uri,
        .broker.verification.certificate = s_ca_pem,
        .credentials.username = s_mqtt_user[0] ? s_mqtt_user : NULL,
        .credentials.authentication.password = s_mqtt_pass[0] ? s_mqtt_pass : NULL,
        .credentials.authentication.certificate = s_cert_pem,
        .credentials.authentication.key = s_key_pem,
    };
    s_mqtt = esp_mqtt_client_init(&cfg);
    if (s_mqtt) {
        esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
        esp_mqtt_client_start(s_mqtt);
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_wifi_up = false;
        s_mqtt_up = false;
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Wi-Fi got IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        s_wifi_up = true;
        start_mqtt();
    }
}

void comms_init(const app_net_cfg_t *cfg) {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_device_id, sizeof(s_device_id), "s3_%02x%02x%02x", mac[3], mac[4], mac[5]);
    strncpy(s_mqtt_uri, cfg->mqtt_uri, sizeof(s_mqtt_uri) - 1);
    strncpy(s_mqtt_user, cfg->mqtt_user, sizeof(s_mqtt_user) - 1);
    strncpy(s_mqtt_pass, cfg->mqtt_pass, sizeof(s_mqtt_pass) - 1);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t wcfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&wcfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t sta = {0};
    strncpy((char *)sta.sta.ssid, cfg->wifi_ssid, sizeof(sta.sta.ssid) - 1);
    strncpy((char *)sta.sta.password, cfg->wifi_pass, sizeof(sta.sta.password) - 1);
    sta.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi STA connecting to SSID='%s'", cfg->wifi_ssid);
}

bool comms_wifi_connected(void) { return s_wifi_up; }
bool comms_mqtt_connected(void) { return s_mqtt_up; }

void comms_publish_telemetry(float mse, ad_status_t status,
                             float rms_mag, float peak_mag, float dom_freq_hz, float aud_rms) {
    if (!s_mqtt_up || !s_mqtt) return;
    const char *st_str = "UNKNOWN";
    if (status == AD_STATUS_NORMAL) st_str = "NORMAL";
    else if (status == AD_STATUS_WARNING) st_str = "WARNING";
    else if (status == AD_STATUS_CRITICAL) st_str = "CRITICAL";
    else if (status == AD_STATUS_IDLE) st_str = "IDLE";
    else if (status == AD_STATUS_UNTRAINED) st_str = "UNTRAINED";

    char topic[64];
    char payload[256];
    snprintf(topic, sizeof(topic), "deviceshield/%s/telemetry", s_device_id);
    snprintf(payload, sizeof(payload),
             "{\"device\":\"%s\",\"mse\":%.5f,\"status\":\"%s\","
             "\"rms\":%.4f,\"peak\":%.4f,\"dom_hz\":%.1f,\"aud_rms\":%.5f}",
             s_device_id, mse, st_str, rms_mag, peak_mag, dom_freq_hz, aud_rms);
    esp_mqtt_client_publish(s_mqtt, topic, payload, 0, 0, 0);
}

void comms_start_ota(const char *url) {
    if (!s_wifi_up) {
        ESP_LOGW(TAG, "OTA skipped: Wi-Fi not connected");
        return;
    }
    ESP_LOGI(TAG, "Starting OTA from %s", url);
    esp_http_client_config_t http_cfg = {
        .url = url,
        .timeout_ms = 10000,
    };
    esp_https_ota_config_t ota_cfg = {
        .http_config = &http_cfg,
    };
    esp_err_t ret = esp_https_ota(&ota_cfg);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "OTA succeeded, restarting...");
        esp_restart();
    } else {
        ESP_LOGE(TAG, "OTA failed: %s", esp_err_to_name(ret));
    }
}
