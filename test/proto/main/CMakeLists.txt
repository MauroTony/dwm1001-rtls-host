idf_component_register(
    SRCS "test_main.cpp" "test_codec.cpp"
    REQUIRES unity rtls_proto
    WHOLE_ARCHIVE
)
