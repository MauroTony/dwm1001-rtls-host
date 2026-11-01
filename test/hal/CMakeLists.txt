# App de testes Unity do HAL (rtls_hal), roda no ESP32 sem fios externos.
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")
# Só o main e as dependências dele: build mais rápido.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rtls_test_hal)

foreach(_comp rtls_hal rtls_proto)
    idf_component_get_property(_lib ${_comp} COMPONENT_LIB)
    target_compile_options(${_lib} PRIVATE -Wall -Wextra -Wpedantic -Wno-error=pedantic)
endforeach()
