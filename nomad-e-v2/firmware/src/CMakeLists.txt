idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "../include"
    REQUIRES esp_driver_gpio esp_driver_ledc esp_driver_spi esp_driver_i2c esp_lcd efuse esp_timer esp_rom soc ulp
)
