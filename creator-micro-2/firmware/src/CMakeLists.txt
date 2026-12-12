idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "../include"
    REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_rmt esp_driver_i2c esp_adc efuse esp_timer esp_rom soc ulp
)
