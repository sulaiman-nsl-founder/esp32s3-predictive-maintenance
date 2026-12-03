#!/usr/bin/env python3
"""
Visualize MPU6050 vibration time-series and FFT spectrum from ESP32-S3 or CSV.
Usage:
  python tools/visualize_vib.py --port COM50 --save vib_plot.png
  python tools/visualize_vib.py --csv sample_vib.csv
"""
import argparse
import csv
import math
import time
import numpy as np
import matplotlib.pyplot as plt


def compute_stats(x: np.ndarray) -> dict:
    rms = float(np.sqrt(np.mean(x ** 2)))
    peak = float(np.max(np.abs(x)))
    std = float(np.std(x))
    crest = peak / rms if rms > 1e-6 else 0.0
    kurt = float(np.mean(((x - np.mean(x)) / (std + 1e-9)) ** 4))
    return {"rms": rms, "peak": peak, "std": std, "crest": crest, "kurtosis": kurt}


def capture_from_serial(port: str, baud: int = 115200) -> np.ndarray:
    import serial
    if not port.startswith("\\\\.\\") and port.upper().startswith("COM"):
        port = "\\\\.\\" + port
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 0.2
    ser.dtr = False
    ser.rts = False
    ser.open()
    rows = []
    try:
        time.sleep(0.2)
        ser.write(b"raw\n")
        ser.flush()
        capturing = False
        deadline = time.time() + 5.0
        while time.time() < deadline:
            line = ser.readline().decode("utf-8", errors="replace").strip()
            if line.startswith("RAW_BEGIN"):
                capturing = True
                rows.clear()
            elif line == "RAW_END" and capturing:
                break
            elif capturing and line.startswith("RAW,"):
                parts = line.split(",")
                if len(parts) == 5:
                    rows.append([float(parts[2]), float(parts[3]), float(parts[4])])
    finally:
        ser.close()
    if not rows:
        raise RuntimeError("No RAW vibration frame received from device")
    return np.array(rows, dtype=np.float32)


def load_csv(path: str) -> np.ndarray:
    rows = []
    with open(path, "r", newline="") as f:
        reader = csv.reader(f)
        for r in reader:
            if not r or r[0].startswith("#") or r[0] == "ax":
                continue
            rows.append([float(r[-3]), float(r[-2]), float(r[-1])])
    return np.array(rows, dtype=np.float32)


def generate_synthetic() -> np.ndarray:
    fs = 500.0
    t = np.arange(256) / fs
    ax = 0.35 * np.sin(2 * math.pi * 50.0 * t) + 0.05 * np.random.randn(256)
    ay = 0.25 * np.cos(2 * math.pi * 50.0 * t) + 0.05 * np.random.randn(256)
    az = 1.00 + 0.10 * np.sin(2 * math.pi * 100.0 * t) + 0.04 * np.random.randn(256)
    return np.stack([ax, ay, az], axis=1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None, help="Serial port (e.g. COM50)")
    ap.add_argument("--csv", default=None, help="CSV file with ax,ay,az columns")
    ap.add_argument("--fs", type=float, default=500.0, help="Sample rate Hz")
    ap.add_argument("--save", default=None, help="Output PNG path")
    args = ap.parse_args()

    if args.port:
        data = capture_from_serial(args.port)
    elif args.csv:
        data = load_csv(args.csv)
    else:
        print("No --port or --csv given; plotting synthetic 50 Hz motor vibration demo.")
        data = generate_synthetic()

    t = np.arange(len(data)) / args.fs
    mag = np.linalg.norm(data, axis=1)
    for name, arr in [("X", data[:, 0]), ("Y", data[:, 1]), ("Z", data[:, 2]), ("MAG", mag)]:
        print(f"{name:4s}: {compute_stats(arr)}")

    # FFT of DC-removed magnitude
    mag_ac = (mag - np.mean(mag)) * np.hanning(len(mag))
    freqs = np.fft.rfftfreq(len(mag), d=1.0 / args.fs)
    psd = np.abs(np.fft.rfft(mag_ac)) / len(mag)

    fig, (ax1, ax2) = plt.subplots(2, 1, figsize=(10, 6))
    ax1.plot(t, data[:, 0], label="X (g)")
    ax1.plot(t, data[:, 1], label="Y (g)")
    ax1.plot(t, data[:, 2], label="Z (g)")
    ax1.set_title("MPU6050 Time-Domain Vibration")
    ax1.set_xlabel("Time (s)")
    ax1.set_ylabel("Acceleration (g)")
    ax1.legend()
    ax1.grid(True, alpha=0.3)

    ax2.plot(freqs[1:], psd[1:])
    ax2.set_title("Vibration Magnitude FFT Spectrum")
    ax2.set_xlabel("Frequency (Hz)")
    ax2.set_ylabel("Amplitude")
    ax2.grid(True, alpha=0.3)
    plt.tight_layout()

    if args.save:
        plt.savefig(args.save, dpi=150)
        print(f"Saved plot to {args.save}")
    else:
        plt.show()


if __name__ == "__main__":
    main()
