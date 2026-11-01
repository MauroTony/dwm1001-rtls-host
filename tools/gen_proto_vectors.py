#!/usr/bin/env python3
"""Gera os vetores de página dos testes do codec (test/proto/main/test_codec.cpp).

Independente do codec em C++: struct + binascii.crc_hqx (CRC-CCITT com
semente 0xFFFF = CRC-16/CCITT-FALSE). Registros com o padrão do T6.0 do
gateway (fill_records() em tests/unit/src/test_host_if.c).
"""
import binascii
import struct


def record(i):
    return struct.pack("<HBBBbH3i3H", 0x1001 + i, (10 * i) & 0xFF, 4, 1, -80, 5 * i,
                       1000 * i, -250 * i, 1000, 30, 35, 0)


def page_rsp(page, n_pages, snapshot, idx):
    value = bytes([page, n_pages, len(idx), snapshot]) + b"".join(record(i) for i in idx)
    value += struct.pack("<H", binascii.crc_hqx(value, 0xFFFF))
    return bytes([0x40, 0x01, 0x00, 0xB1, len(value)]) + value


def c_array(name, data):
    lines = []
    for k in range(0, len(data), 12):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in data[k:k + 12]) + ",")
    return f"const uint8_t {name}[] = {{\n" + "\n".join(lines) + "\n};"


assert binascii.crc_hqx(b"123456789", 0xFFFF) == 0x29B1
print("// pagina 2 de 3 (registros 18 e 19), snapshot 42")
print(c_array("kPageLast", page_rsp(2, 3, 42, [18, 19])))
print("// tabela vazia: pagina 0 de 1, snapshot 1")
print(c_array("kPageEmpty", page_rsp(0, 1, 1, [])))
print("// pagina fora da faixa com CRC certo: page 3, n_pages 3")
print(c_array("kPageOutOfRange", page_rsp(3, 3, 42, [])))
