# rtls_link: transação em três fases com o gateway (request, polling do
# meta-header, resposta), recuperação e novas tentativas. Só header: o enlace
# é um template sobre o transporte, para os testes usarem um gateway simulado.
idf_component_register(
    INCLUDE_DIRS "include"
    REQUIRES rtls_proto esp_timer esp_rom
)
