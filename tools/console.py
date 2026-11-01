#!/usr/bin/env python3
"""Console do ESP32 para a bancada: reinicia a placa e captura a saída.

Exemplos:
  python tools/console.py -p COM14                      # reinicia e mostra 5 s
  python tools/console.py -p COM14 --until "Tests" -s 60
  python tools/console.py -p COM14 --reset none -s 30   # só escuta

Reset pela porta serial (--reset):
  both  DTR e RTS juntos: é o que reinicia a DevKit da bancada, cujo circuito
        só controla o EN e só com os dois sinais (docs/03-bancada.md)
  rts   só o RTS, como no circuito padrão de auto-gravação
  none  não reinicia

Com --until, termina ao ver o texto; se for o resumo do Unity
("N Tests M Failures"), o código de saída é 0 sem falhas e 1 com falhas.

Usa o pyserial, que vem no Python do ESP-IDF (scripts/env.ps1).
"""

import argparse
import re
import sys
import time

import serial

UNITY_SUMMARY = re.compile(rb"(\d+) Tests (\d+) Failures (\d+) Ignored")


def reset(ser, mode):
    if mode == "none":
        return
    ser.rts = True
    if mode == "both":
        ser.dtr = True
    time.sleep(0.15)
    ser.reset_input_buffer()
    ser.rts = False
    ser.dtr = False


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("-p", "--port", required=True)
    parser.add_argument("-b", "--baud", type=int, default=115200)
    parser.add_argument("-s", "--seconds", type=float, default=5.0, help="tempo máximo")
    parser.add_argument("--reset", choices=("both", "rts", "none"), default="both")
    parser.add_argument("--until", help="termina ao ver este texto")
    args = parser.parse_args()

    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")

    ser = serial.Serial()
    ser.port = args.port
    ser.baudrate = args.baud
    ser.timeout = 0.1
    ser.dtr = False
    ser.rts = False
    ser.open()

    reset(ser, args.reset)
    stop = args.until.encode() if args.until else None
    deadline = time.monotonic() + args.seconds
    data = b""
    try:
        while time.monotonic() < deadline:
            chunk = ser.read(4096)
            if chunk:
                sys.stdout.write(chunk.decode("utf-8", errors="replace"))
                sys.stdout.flush()
                data += chunk
                if stop and stop in data:
                    # o resto da linha (ex.: "OK"/"FAIL" depois do resumo)
                    time.sleep(0.3)
                    rest = ser.read(4096)
                    sys.stdout.write(rest.decode("utf-8", errors="replace"))
                    data += rest
                    break
    except KeyboardInterrupt:
        pass
    finally:
        ser.close()

    summary = UNITY_SUMMARY.search(data)
    if summary:
        return 0 if int(summary.group(2)) == 0 else 1
    if stop and stop not in data:
        print(f"\n[console] tempo esgotado sem ver {args.until!r}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
