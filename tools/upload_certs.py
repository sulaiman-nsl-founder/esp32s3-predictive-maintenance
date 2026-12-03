#!/usr/bin/env python3
"""
Upload mTLS MQTT certificates from mqtt_cirtificate/ into ESP32-S3 NVS via serial CLI.
Keeps private keys out of git/GitHub.
Usage:
  python tools/upload_certs.py --port COM50 --dir ..\mqtt_cirtificate
"""
import argparse
import os
import sys
import time
import serial


def upload_one(ser: serial.Serial, key: str, path: str) -> None:
    with open(path, "rb") as f:
        pem = f.read().replace(b"\r\n", b"\n")
    cmd = f"cert {key} {len(pem)}\n".encode("utf-8")
    ser.write(cmd)
    ser.flush()
    time.sleep(0.05)
    # Send in small chunks so USB-Serial/JTAG RX FIFO never overflows
    for i in range(0, len(pem), 64):
        ser.write(pem[i:i + 64])
        ser.flush()
        time.sleep(0.01)

    deadline = time.time() + 5.0
    while time.time() < deadline:
        line = ser.readline().decode("utf-8", errors="replace").strip()
        if line.startswith("[CERT]"):
            print(line)
            return
    raise RuntimeError(f"Timed out waiting for [CERT] ack for {key}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default="COM50")
    ap.add_argument("--dir", default=r"e:\hack_thon_27\pltorm_io\mqtt_cirtificate")
    args = ap.parse_args()

    port = args.port
    if sys.platform == "win32" and port.upper().startswith("COM") and not port.startswith("\\\\.\\"):
        port = "\\\\.\\" + port

    files = [
        ("m_ca",   os.path.join(args.dir, "mqtt_client_ca.pem")),
        ("m_cert", os.path.join(args.dir, "device_client_cert.pem")),
        ("m_key",  os.path.join(args.dir, "device_private_key.pem")),
    ]
    for _, p in files:
        if not os.path.isfile(p):
            print(f"Missing certificate file: {p}", file=sys.stderr)
            sys.exit(1)

    ser = serial.Serial()
    ser.port = port
    ser.baudrate = 115200
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False
    ser.open()
    try:
        time.sleep(0.2)
        for key, p in files:
            upload_one(ser, key, p)
        print("All mTLS certificates saved to NVS! Rebooting device...")
    finally:
        ser.close()


if __name__ == "__main__":
    main()
