cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# Versão do firmware: lida de version.txt pelo IDF (esp_app_get_description()).
project(rtls_host)

# ----------------------------------------------------------------------------
# Warnings rígidos só nos componentes deste projeto.
# ----------------------------------------------------------------------------
# -Wpedantic não vai global: headers do IDF v6.0 usam extensões GNU
# (__FUNCTION__, #include_next) e, com o -Werror que o IDF injeta, o build
# inteiro quebraria. O IDF já põe -Werror, mas rebaixa alguns avisos
# (extra, unused-*); por isso o critério do projeto é nenhuma linha
# "warning:" no build. Componentes só de header (INTERFACE) ficam de fora:
# as flags vazariam para o .elf, cuja unidade de compilação gerada é vazia.
set(_RTLS_STRICT_FLAGS -Wall -Wextra -Wpedantic -Wno-error=pedantic)
set(_RTLS_COMPONENTS main rtls_hal rtls_proto)
foreach(_comp IN LISTS _RTLS_COMPONENTS)
    idf_component_get_property(_lib ${_comp} COMPONENT_LIB)
    if(_lib)
        get_target_property(_type ${_lib} TYPE)
        if(NOT _type STREQUAL "INTERFACE_LIBRARY")
            target_compile_options(${_lib} PRIVATE ${_RTLS_STRICT_FLAGS})
        endif()
    endif()
endforeach()
