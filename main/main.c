#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "tinytrain.h"
#include "vib_features.h"
#include "anomaly_detector.h"
#include "mpu6050.h"
#include "inmp441.h"
#include "axs5106.h"
#include "pins_config.h"
#include "storage.h"
#include "comms.h"
#include "pm_view.h"
#include "roundlcd.h"
#include "driver/gpio.h"

#define PIN_BOOT_BTN 0

static const char *TAG = "main";

static anomaly_detector_t s_ad;
static app_net_cfg_t      s_net_cfg;
static SemaphoreHandle_t  s_ad_mux;
static SemaphoreHandle_t  s_train_sem;
static QueueHandle_t      s_win_queue;

static vf_window_t s_win[2];
static volatile int  s_collect_rem = 0;
static volatile int  s_collect_tot = 30;
static volatile bool s_monitor_on  = true;
static volatile bool s_raw_dump    = false;
static volatile int  s_train_epochs_req = 60;
static volatile bool s_training_active  = false;
static volatile bool s_save_req         = false;
static volatile bool s_reset_req        = false;
static volatile bool s_auto_learn       = false;
static volatile bool s_adapt_on         = true;
static volatile bool s_adapt_retrain    = false;
static volatile uint32_t s_acq_windows  = 0;
static volatile uint32_t s_acq_max_us   = 0;
static volatile float    s_last_ax = 0.0f, s_last_ay = 0.0f, s_last_az = 0.0f;
static volatile float    s_last_aud_rms = 0.0f;

static const char *status_name(ad_status_t st) {
    switch (st) {
        case AD_STATUS_NORMAL:   return "NORMAL";
        case AD_STATUS_WARNING:  return "WARNING";
        case AD_STATUS_CRITICAL: return "CRITICAL";
        case AD_STATUS_IDLE:     return "IDLE";
        default:                 return "UNTRAINED";
    }
}

// Core 1 High-Priority: Non-blocking 500 Hz MPU6050 + I2S DMA acquisition
static void sensor_acq_task(void *arg) {
    (void)arg;
    int buf_idx = 0;
    int sample_idx = 0;
    vf_window_reset(&s_win[0]);
    vf_window_reset(&s_win[1]);

    float aud_buf[128];
    TickType_t last_wake = xTaskGetTickCount();
    const TickType_t period = pdMS_TO_TICKS(2); // 500 Hz (2 ms)

    while (1) {
        int64_t t0 = esp_timer_get_time();

        float ax = 0.0f, ay = 0.0f, az = 1.0f;
        if (mpu6050_is_ready()) {
            mpu6050_read_accel(&ax, &ay, &az);
        }
        s_last_ax = ax; s_last_ay = ay; s_last_az = az;
        s_win[buf_idx].ax[sample_idx] = ax;
        s_win[buf_idx].ay[sample_idx] = ay;
        s_win[buf_idx].az[sample_idx] = az;

        if (inmp441_is_ready()) {
            size_t n_aud = 0;
            if (inmp441_read(aud_buf, 128, &n_aud, 0) == ESP_OK && n_aud > 0) {
                vf_window_push_audio(&s_win[buf_idx], aud_buf, n_aud);
                float sum_sq = 0.0f;
                for (size_t i = 0; i < n_aud; i++) sum_sq += aud_buf[i] * aud_buf[i];
                s_last_aud_rms = sqrtf(sum_sq / (float)n_aud);
            }
        }

        int64_t dt = esp_timer_get_time() - t0;
        if ((uint32_t)dt > s_acq_max_us) s_acq_max_us = (uint32_t)dt;

        sample_idx++;
        if ((sample_idx % 10) == 0 && axs5106_is_ready()) {
            static bool was_down = false;
            uint16_t tx = 0, ty = 0;
            bool down = axs5106_read(&tx, &ty);
            if (down && !was_down) {
                int btn = pm_view_hit_test(tx, ty);
                printf("[TOUCH] x=%u y=%u btn=%d\n", (unsigned)tx, (unsigned)ty, btn);
                if (btn == PM_BTN_LEARN) {
                    if (s_collect_rem > 0 || s_training_active) {
                        s_collect_rem = 0;
                        s_auto_learn = false;
                    } else if (!s_training_active) {
                        s_auto_learn = true;
                        s_collect_tot = 30;
                        s_collect_rem = 30;
                    }
                } else if (btn == PM_BTN_RESET && !s_training_active) {
                    s_collect_rem = 0;
                    s_auto_learn = false;
                    s_reset_req = true;
                }
            }
            was_down = down;
        }
        if (sample_idx >= VF_VIB_SAMPLES) {
            int done_idx = buf_idx;
            buf_idx ^= 1;
            sample_idx = 0;
            vf_window_reset(&s_win[buf_idx]);
            s_acq_windows++;
            xQueueSend(s_win_queue, &done_idx, 0);
        }

        vTaskDelayUntil(&last_wake, period);
    }
}

// Core 1 Medium-Priority: Feature extraction & real-time anomaly scoring
static void infer_task(void *arg) {
    (void)arg;
    int win_idx = 0;
    float feat[VF_NUM_FEATURES];

    while (1) {
        if (xQueueReceive(s_win_queue, &win_idx, portMAX_DELAY) != pdTRUE) continue;

        if (s_raw_dump) {
            s_raw_dump = false;
            printf("RAW_BEGIN,%d\n", VF_VIB_SAMPLES);
            for (int i = 0; i < VF_VIB_SAMPLES; i++) {
                printf("RAW,%d,%.4f,%.4f,%.4f\n", i,
                       s_win[win_idx].ax[i], s_win[win_idx].ay[i], s_win[win_idx].az[i]);
            }
            printf("RAW_END\n");
        }

        vf_extract(&s_win[win_idx], feat);

        // Feature indices: [15]=mag_rms, [16]=mag_peak, [24]=dom_freq_norm, [26]=aud_rms
        float mag_rms = feat[15];
        float mag_peak = feat[16];
        float dom_hz = feat[24] * (VF_VIB_FS * 0.5f);
        float aud_rms = feat[26];

        if (s_collect_rem > 0) {
            if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(50)) == pdTRUE) {
                int cnt = ad_add_healthy_sample(&s_ad, feat);
                xSemaphoreGive(s_ad_mux);
                s_collect_rem--;
                int done = s_collect_tot - s_collect_rem;
                pm_view_collect(done, s_collect_tot, mag_rms, aud_rms);
                printf("[COLLECT] sample=%d rem=%d mag_rms=%.3f dom_hz=%.1f aud_rms=%.4f\n",
                       cnt, s_collect_rem, mag_rms, dom_hz, aud_rms);
                if (cnt < 0 || s_collect_rem == 0) {
                    s_collect_rem = 0;
                    if (s_auto_learn) {
                        printf("[AUTO] Collection done -> starting training...\n");
                        s_train_epochs_req = 60;
                        xSemaphoreGive(s_train_sem);
                    } else {
                        printf("[COLLECT] Done! Run 'train' to train on-device.\n");
                    }
                }
            }
            continue;
        }

        if (s_reset_req) {
            s_reset_req = false;
            if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(200)) == pdTRUE) {
                ad_reset(&s_ad);
                xSemaphoreGive(s_ad_mux);
                printf("[UI] Model reset\n");
                pm_view_message("RESET OK", "TAP LEARN");
            }
        }

        if (s_save_req) {
            s_save_req = false;
            if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(200)) == pdTRUE) {
                esp_err_t se = storage_save_model(&s_ad);
                xSemaphoreGive(s_ad_mux);
                printf("[TOUCH] save -> %s\n", esp_err_to_name(se));
                pm_view_message("SAVED", se == ESP_OK ? "NVS OK" : "ERR");
            }
        }

        if (s_training_active) {
            // Do not contend with active training epoch; sensor_acq_task keeps running freely
            continue;
        }

        ad_status_t raw_st = AD_STATUS_UNTRAINED;
        float mse = 0.0f;
        if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
            mse = ad_score(&s_ad, feat, &raw_st);
            if (s_adapt_on && raw_st == AD_STATUS_NORMAL && mse < s_ad.warn_thresh * 0.65f) {
                static int s_adapt_cnt = 0;
                ad_adapt_push(&s_ad, feat);
                s_adapt_cnt++;
                if (s_adapt_cnt >= 20 && !s_training_active) {
                    s_adapt_cnt = 0;
                    s_adapt_retrain = true;
                    s_train_epochs_req = 2;
                    xSemaphoreGive(s_train_sem);
                }
            }
            xSemaphoreGive(s_ad_mux);
        }

        // 3-of-5 persistence filter to reject transient external noise (claps/speech)
        static ad_status_t s_hist[5] = { AD_STATUS_NORMAL, AD_STATUS_NORMAL, AD_STATUS_NORMAL, AD_STATUS_NORMAL, AD_STATUS_NORMAL };
        static int s_hist_pos = 0;
        ad_status_t st = raw_st;
        if (raw_st == AD_STATUS_IDLE || raw_st == AD_STATUS_UNTRAINED) {
            for (int i = 0; i < 5; i++) s_hist[i] = AD_STATUS_NORMAL;
        } else {
            s_hist[s_hist_pos] = raw_st;
            s_hist_pos = (s_hist_pos + 1) % 5;
            int anom_cnt = 0, crit_cnt = 0;
            for (int i = 0; i < 5; i++) {
                if (s_hist[i] == AD_STATUS_WARNING || s_hist[i] == AD_STATUS_CRITICAL) anom_cnt++;
                if (s_hist[i] == AD_STATUS_CRITICAL) crit_cnt++;
            }
            if (crit_cnt >= 3) st = AD_STATUS_CRITICAL;
            else if (anom_cnt >= 3) st = AD_STATUS_WARNING;
            else st = AD_STATUS_NORMAL;
        }

        if (s_monitor_on) {
            printf("[PRED] mse=%.5f status=%s raw=%s mag_rms=%.3f peak=%.3f dom_hz=%.1f aud_rms=%.4f acq_w=%lu\n",
                   mse, status_name(st), status_name(raw_st), mag_rms, mag_peak, dom_hz, aud_rms,
                   (unsigned long)s_acq_windows);
            pm_view_predict(mse, s_ad.warn_thresh, s_ad.crit_thresh, st,
                            mag_rms, dom_hz, aud_rms,
                            mpu6050_is_ready(), inmp441_is_ready(), comms_wifi_connected());
            comms_publish_telemetry(mse, st, mag_rms, mag_peak, dom_hz, aud_rms);
        }
    }
}

// Core 0 Low-Priority: Non-blocking on-device Adam training
static void train_task(void *arg) {
    (void)arg;
    while (1) {
        if (xSemaphoreTake(s_train_sem, portMAX_DELAY) != pdTRUE) continue;

        int epochs = s_train_epochs_req;
        bool is_adapt = s_adapt_retrain;
        s_adapt_retrain = false;
        s_training_active = true;
        uint32_t win_before = s_acq_windows;
        int64_t t_start = esp_timer_get_time();

        if (!is_adapt) {
            printf("[TRAIN] Starting %d epochs on Core %d...\n", epochs, xPortGetCoreID());
        }
        for (int e = 1; e <= epochs; e++) {
            float loss = -1.0f;
            if (xSemaphoreTake(s_ad_mux, portMAX_DELAY) == pdTRUE) {
                loss = ad_train_epoch(&s_ad);
                xSemaphoreGive(s_ad_mux);
            }
            if (loss < 0.0f) {
                if (!is_adapt) printf("[TRAIN] Need >= 2 healthy samples first (have %d)\n", s_ad.n_samples);
                break;
            }
            if (!is_adapt && (e == 1 || e % 10 == 0 || e == epochs)) {
                printf("[TRAIN] epoch %d/%d loss=%.5f\n", e, epochs, loss);
                pm_view_train(e, epochs, loss);
            }
            vTaskDelay(pdMS_TO_TICKS(2)); // yield so Wi-Fi/CLI stay responsive
        }

        if (!is_adapt) {
            if (xSemaphoreTake(s_ad_mux, portMAX_DELAY) == pdTRUE) {
                if (s_ad.epochs_trained > 0) {
                    ad_calibrate_thresholds(&s_ad);
                    if (s_auto_learn) {
                        storage_save_model(&s_ad);
                        pm_view_message("READY!", "MODEL SAVED");
                    }
                }
                xSemaphoreGive(s_ad_mux);
            }
            int64_t elapsed_ms = (esp_timer_get_time() - t_start) / 1000;
            uint32_t win_during = s_acq_windows - win_before;
            printf("[TRAIN] Done in %lld ms | acq_windows_during_train=%lu | warn=%.5f crit=%.5f\n",
                   (long long)elapsed_ms, (unsigned long)win_during,
                   s_ad.warn_thresh, s_ad.crit_thresh);
        }
        s_auto_learn = false;
        s_training_active = false;
    }
}

static void print_help(void) {
    printf("\nCommands:\n"
           "  collect [n]          Collect n healthy windows (default 30)\n"
           "  train [epochs]       Train autoencoder on-device (default 60)\n"
           "  monitor <on|off>     Toggle real-time anomaly telemetry\n"
           "  thresh <warn> <crit> Set warning and critical MSE thresholds\n"
           "  save                 Save weights & norm stats to NVS flash\n"
           "  load                 Load weights & norm stats from NVS flash\n"
           "  reset                Reset model weights and collected samples\n"
           "  sensor               Print instant MPU6050 + INMP441 readings\n"
           "  raw                  Dump one 256-sample vibration window as CSV\n"
           "  status               Show model, sensors, and network status\n"
           "  wifi <ssid> <pass>   Save Wi-Fi credentials to NVS\n"
           "  mqtt <uri>           Save MQTT broker URI to NVS\n"
           "  ota <url>            Start HTTP/HTTPS OTA firmware update\n"
           "  help                 Show this help\n\n");
}

static void handle_cmd(char *line) {
    char *cmd = strtok(line, " \t\r\n");
    if (!cmd) return;

    if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "learn") == 0) {
        s_auto_learn = true;
        s_collect_tot = 30;
        s_collect_rem = 30;
        printf("[CLI] Auto-learn started (30 samples -> 60 epochs -> NVS save)...\n");
    } else if (strcmp(cmd, "collect") == 0) {
        char *arg = strtok(NULL, " \t\r\n");
        int n = arg ? atoi(arg) : 30;
        if (n < 2) n = 2;
        if (n > AD_MAX_SAMPLES) n = AD_MAX_SAMPLES;
        s_collect_tot = n;
        s_collect_rem = n;
        printf("[CLI] Collecting %d healthy windows...\n", n);
    } else if (strcmp(cmd, "train") == 0) {
        char *arg = strtok(NULL, " \t\r\n");
        int ep = arg ? atoi(arg) : 60;
        if (ep < 1) ep = 1;
        s_train_epochs_req = ep;
        xSemaphoreGive(s_train_sem);
    } else if (strcmp(cmd, "monitor") == 0) {
        char *arg = strtok(NULL, " \t\r\n");
        if (arg && strcmp(arg, "off") == 0) s_monitor_on = false;
        else s_monitor_on = true;
        printf("[CLI] monitor=%s\n", s_monitor_on ? "on" : "off");
    } else if (strcmp(cmd, "thresh") == 0) {
        char *a1 = strtok(NULL, " \t\r\n");
        char *a2 = strtok(NULL, " \t\r\n");
        if (a1 && a2) {
            float w = strtof(a1, NULL), c = strtof(a2, NULL);
            if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
                ad_set_thresholds(&s_ad, w, c);
                xSemaphoreGive(s_ad_mux);
            }
            printf("[CLI] Thresholds updated: warn=%.5f crit=%.5f\n", s_ad.warn_thresh, s_ad.crit_thresh);
        } else {
            printf("Usage: thresh <warn> <crit>\n");
        }
    } else if (strcmp(cmd, "save") == 0) {
        if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
            esp_err_t e = storage_save_model(&s_ad);
            xSemaphoreGive(s_ad_mux);
            printf("[CLI] save -> %s\n", esp_err_to_name(e));
        }
    } else if (strcmp(cmd, "load") == 0) {
        if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
            esp_err_t e = storage_load_model(&s_ad);
            xSemaphoreGive(s_ad_mux);
            printf("[CLI] load -> %s\n", esp_err_to_name(e));
        }
    } else if (strcmp(cmd, "reset") == 0) {
        if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(500)) == pdTRUE) {
            ad_reset(&s_ad);
            xSemaphoreGive(s_ad_mux);
            printf("[CLI] Model reset\n");
        }
    } else if (strcmp(cmd, "sensor") == 0) {
        printf("[SENSOR] MPU=%s (ax=%.3f ay=%.3f az=%.3f g) | INMP441=%s (rms=%.5f)\n",
               mpu6050_is_ready() ? "READY" : "ERR", s_last_ax, s_last_ay, s_last_az,
               inmp441_is_ready() ? "READY" : "ERR", s_last_aud_rms);
    } else if (strcmp(cmd, "raw") == 0) {
        s_raw_dump = true;
    } else if (strcmp(cmd, "status") == 0) {
        printf("[STATUS] samples=%d epochs=%d loss=%.5f warn=%.5f crit=%.5f "
               "mpu=%d mic=%d wifi=%d mqtt=%d acq_w=%lu max_acq_us=%lu\n",
               s_ad.n_samples, s_ad.epochs_trained, s_ad.last_loss,
               s_ad.warn_thresh, s_ad.crit_thresh,
               mpu6050_is_ready(), inmp441_is_ready(),
               comms_wifi_connected(), comms_mqtt_connected(),
               (unsigned long)s_acq_windows, (unsigned long)s_acq_max_us);
    } else if (strcmp(cmd, "wifi") == 0) {
        char *ssid = strtok(NULL, " \t\r\n");
        char *pass = strtok(NULL, " \t\r\n");
        if (ssid && pass) {
            strncpy(s_net_cfg.wifi_ssid, ssid, sizeof(s_net_cfg.wifi_ssid) - 1);
            strncpy(s_net_cfg.wifi_pass, pass, sizeof(s_net_cfg.wifi_pass) - 1);
            storage_save_net_cfg(&s_net_cfg);
            printf("[CLI] Saved Wi-Fi '%s' (reboot to apply)\n", s_net_cfg.wifi_ssid);
        }
    } else if (strcmp(cmd, "mqtt") == 0) {
        char *uri = strtok(NULL, " \t\r\n");
        if (uri) {
            strncpy(s_net_cfg.mqtt_uri, uri, sizeof(s_net_cfg.mqtt_uri) - 1);
            storage_save_net_cfg(&s_net_cfg);
            printf("[CLI] Saved MQTT URI '%s' (reboot to apply)\n", s_net_cfg.mqtt_uri);
        }
    } else if (strcmp(cmd, "ota") == 0) {
        char *url = strtok(NULL, " \t\r\n");
        if (url) comms_start_ota(url);
    } else if (strcmp(cmd, "idle") == 0) {
        char *a = strtok(NULL, " \t\r\n");
        if (a) {
            float g = strtof(a, NULL);
            if (xSemaphoreTake(s_ad_mux, pdMS_TO_TICKS(100)) == pdTRUE) {
                ad_set_idle_threshold(&s_ad, g);
                xSemaphoreGive(s_ad_mux);
            }
            printf("[CLI] idle_thresh=%.4f g\n", s_ad.idle_thresh);
        }
    } else if (strcmp(cmd, "adapt") == 0) {
        char *a = strtok(NULL, " \t\r\n");
        s_adapt_on = !(a && strcmp(a, "off") == 0);
        printf("[CLI] adapt=%s\n", s_adapt_on ? "on" : "off");
    } else if (strcmp(cmd, "cert") == 0) {
        char *key = strtok(NULL, " \t\r\n");
        char *len_s = strtok(NULL, " \t\r\n");
        if (key && len_s) {
            int len = atoi(len_s);
            if (len > 0 && len < 8192) {
                char *buf = (char *)malloc((size_t)len + 1);
                if (buf) {
                    int got = 0;
                    while (got < len) {
                        int ch = fgetc(stdin);
                        if (ch == EOF) {
                            vTaskDelay(pdMS_TO_TICKS(5));
                            continue;
                        }
                        buf[got++] = (char)ch;
                    }
                    buf[len] = '\0';
                    esp_err_t ce = storage_save_cert(key, buf);
                    free(buf);
                    printf("[CERT] %s (%d bytes) -> %s\n", key, len, esp_err_to_name(ce));
                }
            }
        }
    } else if (strcmp(cmd, "rot") == 0) {
        char *hex = strtok(NULL, " \t\r\n");
        if (hex) {
            uint8_t m = (uint8_t)strtoul(hex, NULL, 16);
            rl_hw_set_madctl(m);
            printf("[CLI] MADCTL=0x%02X\n", m);
        }
    } else {
        printf("[CLI] Unknown command '%s'. Type 'help'.\n", cmd);
    }
}

static void cli_task(void *arg) {
    (void)arg;
    char line[192];
    size_t pos = 0;
    print_help();
    while (1) {
        int c = fgetc(stdin);
        if (c == EOF) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (c == '\n' || c == '\r') {
            if (pos > 0) {
                line[pos] = '\0';
                handle_cmd(line);
                pos = 0;
            }
        } else if (pos < sizeof(line) - 1) {
            line[pos++] = (char)c;
        }
    }
}

static void button_task(void *arg) {
    (void)arg;
    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << PIN_BOOT_BTN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&btn_cfg);

    while (1) {
        if (gpio_get_level(PIN_BOOT_BTN) == 0) {
            int held_ms = 0;
            while (gpio_get_level(PIN_BOOT_BTN) == 0 && held_ms < 1200) {
                vTaskDelay(pdMS_TO_TICKS(50));
                held_ms += 50;
            }
            if (held_ms >= 1000) {
                printf("[BTN] Long press -> train 60\n");
                s_train_epochs_req = 60;
                xSemaphoreGive(s_train_sem);
            } else {
                printf("[BTN] Short press -> collect 30\n");
                s_collect_tot = 30;
                s_collect_rem = 30;
            }
            while (gpio_get_level(PIN_BOOT_BTN) == 0) {
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

void app_main(void) {
    printf("\n========================================\n");
    printf("ESP32-S3 Predictive Maintenance Ready\n");
    printf("MPU6050: SCL=%d SDA=%d | INMP441: WS=%d SCK=%d SD=%d\n",
           PIN_MPU_SCL, PIN_MPU_SDA, PIN_I2S_WS, PIN_I2S_SCK, PIN_I2S_SD);
    printf("========================================\n\n");

    if (pm_view_init() == 0) {
        pm_view_message("PM-AI READY", "ESP32-S3");
    }

    ESP_ERROR_CHECK(storage_init());
    storage_load_net_cfg(&s_net_cfg);

    s_ad_mux = xSemaphoreCreateMutex();
    s_train_sem = xSemaphoreCreateBinary();
    s_win_queue = xQueueCreate(4, sizeof(int));

    if (ad_init(&s_ad, 0x20261203u) != 0) {
        ESP_LOGE(TAG, "ad_init failed!");
        return;
    }
    if (storage_load_model(&s_ad) != ESP_OK) {
        ESP_LOGI(TAG, "No saved model in NVS; starting fresh.");
    }

    if (mpu6050_init() != ESP_OK) {
        ESP_LOGW(TAG, "MPU6050 init failed (check wiring SCL=%d SDA=%d)", PIN_MPU_SCL, PIN_MPU_SDA);
    }
    if (axs5106_init(mpu6050_get_bus()) != ESP_OK) {
        ESP_LOGW(TAG, "AXS5106L touch init failed");
    } else {
        // AXS5106L NACKs I2C reads when idle/untouched; suppress per-poll NACK log spam
        esp_log_level_set("i2c.master", ESP_LOG_NONE);
    }
    if (inmp441_init() != ESP_OK) {
        ESP_LOGW(TAG, "INMP441 init failed (check wiring WS=%d SCK=%d SD=%d)", PIN_I2S_WS, PIN_I2S_SCK, PIN_I2S_SD);
    }

    comms_init(&s_net_cfg);

    // Core 1: Real-time sampling and inference
    xTaskCreatePinnedToCore(sensor_acq_task, "sensor_acq", 4096, NULL, 6, NULL, 1);
    xTaskCreatePinnedToCore(infer_task,      "infer",      6144, NULL, 4, NULL, 1);

    // Core 0: On-device training, CLI, and BOOT button
    xTaskCreatePinnedToCore(train_task,      "train",      6144, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(cli_task,        "cli",        4096, NULL, 3, NULL, 0);
    xTaskCreatePinnedToCore(button_task,     "button",     4096, NULL, 2, NULL, 0);
}
