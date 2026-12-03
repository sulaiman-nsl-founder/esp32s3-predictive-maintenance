idf_component_register(
    SRCS "mpu6050.c" "inmp441.c"
    INCLUDE_DIRS "include"
    REQUIRES driver esp_driver_i2c esp_driver_i2s
)
