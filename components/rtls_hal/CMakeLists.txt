# rtls_hal: SPI mestre com CS por GPIO, DRDY por interrupção e nRESET do
# gateway, sobre os drivers do IDF.
idf_component_register(
    SRCS
        "src/spi_master.cpp"
        "src/drdy.cpp"
        "src/gateway_reset.cpp"
        "src/error.cpp"
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio esp_driver_spi esp_timer esp_rom freertos log rtls_proto
)
