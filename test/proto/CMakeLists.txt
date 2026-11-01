# App de testes Unity do codec (rtls_proto), roda no ESP32.
cmake_minimum_required(VERSION 3.16)

set(EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../components")
# Só o main e as dependências dele: build mais rápido.
set(COMPONENTS main)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(rtls_test_proto)

idf_component_get_property(_lib rtls_proto COMPONENT_LIB)
target_compile_options(${_lib} PRIVATE -Wall -Wextra -Wpedantic -Wno-error=pedantic)
