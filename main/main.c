#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_chip_info.h"
#include "esp_flash.h"

void app_main(void)
{
    esp_chip_info_t chip_info;
    esp_chip_info(&chip_info);

    uint32_t flash_size = 0;
    esp_flash_get_size(NULL, &flash_size);

    printf("\n========================================\n");
    printf("ESP32-S3 Predictive Maintenance Ready\n");
    printf("Cores: %d | Flash: %lu MB\n", chip_info.cores, (unsigned long)(flash_size / (1024 * 1024)));
    printf("Commissioning Banner OK\n");
    printf("========================================\n\n");

    int tick = 0;
    while (1) {
        printf("[COMMISSION] alive tick=%d\n", tick++);
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
