#!/usr/bin/env python3
"""
Serial monitor helper for ESP32-S3 closed-loop testing.
Resets the board via DTR/RTS, captures serial output for a fixed timeout,
and exits cleanly so the terminal never hangs.
"""
import argparse
import sys
import time
import serial


def main():
    parser = argparse.ArgumentParser(description="ESP32-S3 Serial Monitor")
    parser.add_argument("--port", default="COM50", help="Serial port (default: COM50)")
    parser.add_argument("--baud", type=int, default=115200, help="Baud rate (default: 115200)")
    parser.add_argument("--timeout", type=float, default=10.0, help="Capture duration in seconds")
    parser.add_argument("--cmd", default=None, help="Optional command to send after boot")
    parser.add_argument("--no-reset", action="store_true", help="Do not toggle DTR/RTS reset")
    args = parser.parse_args()

    port = args.port
    if sys.platform == "win32" and port.upper().startswith("COM") and not port.startswith("\\\\.\\"):
        port = "\\\\.\\" + port

    ser = serial.Serial()
    ser.port = port
    ser.baudrate = args.baud
    ser.timeout = 0.1
    ser.dtr = False
    ser.rts = False
    try:
        ser.open()
    except serial.SerialException as e:
        print(f"[monitor.py] Failed to open {args.port}: {e}", file=sys.stderr)
        sys.exit(1)

    if not args.no_reset:
        ser.dtr = False
        ser.rts = False
        time.sleep(0.05)
        ser.rts = True
        time.sleep(0.1)
        ser.rts = False
        time.sleep(0.05)

    start = time.time()
    cmd_sent = False
    try:
        while time.time() - start < args.timeout:
            if args.cmd and not cmd_sent and (time.time() - start) > 2.0:
                ser.write((args.cmd + "\n").encode("utf-8"))
                ser.flush()
                cmd_sent = True
            line = ser.readline()
            if line:
                print(line.decode("utf-8", errors="replace"), end="", flush=True)
    finally:
        ser.close()


if __name__ == "__main__":
    main()
