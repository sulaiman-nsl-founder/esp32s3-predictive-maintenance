# ESP32-S3 On-Device Predictive Maintenance AI

Extends `tinytrain` (plain C99 MLP + Adam + binary persistence) into an ESP-IDF dual-core predictive maintenance engine fusing **MPU6050 vibration** and **INMP441 acoustic** features on an **ESP32-S3 N16R8**.

## Hardware Pinout
| Peripheral | Signal | ESP32-S3 GPIO |
|---|---|---|
| MPU6050 (I2C) | SCL | `GPIO 41` |
| MPU6050 (I2C) | SDA | `GPIO 42` |
| INMP441 (I2S) | WS (LRCLK) | `GPIO 6` |
| INMP441 (I2S) | SCK (BCLK) | `GPIO 5` |
| INMP441 (I2S) | SD (DOUT) | `GPIO 4` |

## FreeRTOS Architecture
- **Core 1, Priority 6 (`sensor_acq_task`)**: 500 Hz MPU6050 + 16 kHz I2S DMA double-buffered acquisition. Never blocks on training or flash I/O.
- **Core 1, Priority 4 (`infer_task`)**: Extracts 32 fused features (RMS, peak, std, crest factor, kurtosis, 4 FFT bands, dominant frequency, spectral entropy, + 6 acoustic features), Z-score normalizes, runs the `32-16-8-16-32` TinyTrain autoencoder, and scores MSE reconstruction error.
- **Core 0, Priority 2 (`train_task`)**: Trains the autoencoder directly on-device via Adam with epoch-level yielding.
- **Core 0, Priority 3 (`cli_task`)**: USB-Serial/JTAG interactive CLI (`collect`, `train`, `monitor`, `thresh`, `save`, `load`, `status`, `sensor`, `raw`, `wifi`, `mqtt`, `ota`).

## Testing
### 1. Host Unit Tests (in CI / GCC)
```bash
gcc -std=c99 -O2 -Wall -Icomponents/tinytrain/include -Icomponents/vib_features/include -Icomponents/anomaly_detector/include \
  components/tinytrain/tinytrain.c components/vib_features/vib_features.c components/anomaly_detector/anomaly_detector.c \
  tests/host_test.c -lm -o host_test && ./host_test
```

### 2. Python Dataset & Visualization Tools
```bash
python tools/test_dataset.py
python tools/visualize_vib.py --port COM50
```

### 3. Hardware Flashing & Verification
```powershell
python -m esptool --chip esp32s3 --port \\.\COM50 --before usb_reset --after watchdog_reset --baud 460800 write_flash 0x0 merged-firmware.bin
python tools/monitor.py --port COM50 --timeout 10 --no-reset
```
