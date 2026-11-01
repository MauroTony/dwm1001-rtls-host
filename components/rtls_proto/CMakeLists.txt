# rtls_proto: codec puro do protocolo SPI com o gateway (sem IDF no caminho
# de cálculo): requests, envelope, INFO, páginas com CRC.
idf_component_register(
    SRCS "src/codec.cpp"
    INCLUDE_DIRS "include"
)
