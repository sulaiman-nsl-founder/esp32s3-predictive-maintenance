idf_component_register(
    SRCS "main.c" "storage.c" "comms.c"
    INCLUDE_DIRS "."
    REQUIRES tinytrain vib_features anomaly_detector sensors display
             nvs_flash esp_wifi esp_event esp_netif mqtt esp_http_client esp_https_ota esp_driver_gpio
)
