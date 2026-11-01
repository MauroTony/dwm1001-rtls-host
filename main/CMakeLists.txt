idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_app_format esp_hw_support log rtls_hal rtls_proto
)
