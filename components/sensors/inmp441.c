#include "inmp441.h"
#include "pins_config.h"
#include "driver/i2s_std.h"
#include "esp_log.h"

static const char *TAG = "inmp441";
static i2s_chan_handle_t s_rx_chan = NULL;
static bool s_ready = false;

esp_err_t inmp441_init(void) {
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 256;
    esp_err_t err = i2s_new_channel(&chan_cfg, NULL, &s_rx_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_new_channel failed: %s", esp_err_to_name(err));
        return err;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(INMP441_FS_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = PIN_I2S_SCK,
            .ws   = PIN_I2S_WS,
            .dout = I2S_GPIO_UNUSED,
            .din  = PIN_I2S_SD,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

    err = i2s_channel_init_std_mode(s_rx_chan, &std_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_channel_init_std_mode failed: %s", esp_err_to_name(err));
        return err;
    }
    err = i2s_channel_enable(s_rx_chan);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2s_channel_enable failed: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "INMP441 I2S initialized (WS=%d SCK=%d SD=%d @ %d Hz)",
             PIN_I2S_WS, PIN_I2S_SCK, PIN_I2S_SD, INMP441_FS_HZ);
    s_ready = true;
    return ESP_OK;
}

esp_err_t inmp441_read(float *out_pcm, size_t max_samples, size_t *out_count, uint32_t timeout_ms) {
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    int32_t raw[256];
    size_t want = (max_samples < 256) ? max_samples : 256;
    size_t bytes_read = 0;
    esp_err_t err = i2s_channel_read(s_rx_chan, raw, want * sizeof(int32_t), &bytes_read, timeout_ms);
    if (err != ESP_OK) {
        *out_count = 0;
        return err;
    }
    size_t n = bytes_read / sizeof(int32_t);
    const float inv = 1.0f / 2147483648.0f;
    for (size_t i = 0; i < n; i++) {
        out_pcm[i] = (float)raw[i] * inv;
    }
    *out_count = n;
    return ESP_OK;
}

bool inmp441_is_ready(void) {
    return s_ready;
}
