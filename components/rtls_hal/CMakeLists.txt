# rtls_hal: SPI mestre com CS por GPIO, DRDY e nRESET do gateway.
# H0: só a pinagem (header). O driver entra no H1.
idf_component_register(
    INCLUDE_DIRS "include"
    REQUIRES esp_driver_gpio esp_driver_spi
)
