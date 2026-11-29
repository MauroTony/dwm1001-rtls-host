idf_component_register(
    SRCS "test_main.cpp" "test_reader.cpp"
    INCLUDE_DIRS "." "../../common"
    REQUIRES unity rtls_reader rtls_link rtls_proto esp_timer
    WHOLE_ARCHIVE
)
