idf_component_register(
    SRCS "test_main.cpp" "test_hal.cpp"
    REQUIRES unity rtls_hal esp_driver_gpio esp_hal_gpspi esp_rom esp_timer freertos
    WHOLE_ARCHIVE
)
