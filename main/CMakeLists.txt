idf_component_register(
    SRCS "main.cpp" "reader_task.cpp"
    INCLUDE_DIRS "."
    REQUIRES esp_app_format esp_hw_support esp_timer freertos log rtls_hal rtls_link rtls_proto
             rtls_reader
)
