idf_component_register(
    SRCS "test_main.cpp" "test_link.cpp"
    INCLUDE_DIRS "." "../../common"
    REQUIRES unity rtls_link rtls_proto esp_timer
    WHOLE_ARCHIVE
)
