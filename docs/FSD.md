# Functional Specification Document (FSD)
## ESP32-S3 On-Device Predictive Maintenance AI (Vibration + Acoustic Fusion)

---

## 1. System Overview & Hardware
- **Target MCU**: ESP32-S3 N16R8 (16 MB Flash, 8 MB OPI PSRAM, Dual-Core Xtensa LX7)
- **Local USB Serial Port**: `COM50` (115200 baud)
- **Framework**: ESP-IDF (C99), compiled via GitHub Actions (`espressif/idf` Docker image)
- **Sensors**:
  - **MPU6050 (I2C)**: `SCL = GPIO 41`, `SDA = GPIO 42`, Address = `0x68` (AD0=GND), no `INT` pin (polled via FreeRTOS `vTaskDelayUntil`).
  - **INMP441 (I2S)**: `WS = GPIO 6`, `SCK = GPIO 5`, `SD = GPIO 4` (16 kHz, 24/32-bit mono).
- **Connectivity**:
  - Wi-Fi STA (Default SSID: `Nsl`, Password: `12345678`, overridable via NVS/CLI).
  - Optional MQTT telemetry & alerts.
  - USB flashing primary (`esptool.py` at `0x0`), dual-OTA partition table (`partitions_16MB_ota.csv`) for OTA readiness.

---

## 2. Software Architecture

### 2.1 Core Engine (`components/tinytrain`)
- Preserves `tinytrain.c/.h` (flat `float *params`, He init, ReLU, Adam optimizer, `tt_save`/`tt_load` binary blob).
- Adds non-breaking **Autoencoder / Regression** support:
  - `tt_forward_linear()`: Linear output layer (no Softmax).
  - `tt_accum_grad_mse()`: MSE loss $\frac{1}{N}\sum (\hat{y}_i - y_i)^2$ and backprop.

### 2.2 Sensor Fusion & Feature Extraction (`components/vib_features`)
- Pure C99, zero ESP-IDF dependencies (100% host-testable).
- **MPU6050 Vibration Window** (e.g., 256 samples @ 500 Hz = 512 ms):
  - Per-axis (X, Y, Z) + Magnitude: **RMS**, **Peak**, **Std Dev**, **Crest Factor**, **Kurtosis**.
  - Frequency-domain (Hann window + Radix-2 FFT): **Spectral Energy Bands**, **Dominant Frequency**, **Spectral Entropy**.
- **INMP441 Acoustic Window** (512 ms @ 16 kHz):
  - **RMS Loudness**, **Zero-Crossing Rate**, **Spectral Centroid**, **Band Energies**.
- **Feature Vector**: Fused fixed-length float vector, Z-score normalized ($\frac{x - \mu}{\sigma}$) using Welford's online stats collected during the healthy baseline.

### 2.3 FreeRTOS Task Architecture (Non-Blocking Sampling)
- **Core 1 — `sensor_acq_task` (High Priority)**:
  - Polls MPU6050 at 500 Hz and reads I2S DMA buffer; pushes raw windows into a FreeRTOS ring/double buffer. Never blocks on training or flash I/O.
- **Core 1 — `infer_task` (Medium Priority)**:
  - Extracts fused features, runs `tt_forward_linear()`, computes MSE reconstruction error (anomaly score), compares against configurable warning/critical thresholds, and emits alerts.
- **Core 0 — `train_task` (Low Priority)**:
  - Runs on-device Adam epochs over healthy baseline samples stored in PSRAM/heap, yielding periodically (`vTaskDelay(1)`) so Core 0 Wi-Fi/MQTT and Core 1 sampling remain responsive.
- **Core 0 — `comms_task` (Low Priority)**:
  - Handles Serial CLI (`collect`, `train`, `monitor`, `thresh`, `save`, `load`, `status`, `wifi`) and MQTT publishing.

### 2.4 Flash Persistence
- **SPIFFS / LittleFS** (or NVS): Stores `tt_save()` model blob, normalization stats (`mean[]`, `std[]`), and warning/critical thresholds.

---

## 3. Phased Milestones

- **Phase 0 (Commission)**: Minimal Hello World firmware, GitHub Actions `espressif/idf` build -> `merged-firmware.bin`, flash to `COM50`, verify serial banner via `tools/monitor.py`.
- **Phase 1 (Core ML & Features)**: Port/extend `tinytrain` with MSE autoencoder; implement `vib_features` (time + FFT + acoustic fusion + Z-score). Verify with **Host Tests**.
- **Phase 2 (Drivers & FreeRTOS)**: Implement `mpu6050` I2C driver, `inmp441` I2S driver, and non-blocking dual-core FreeRTOS pipeline.
- **Phase 3 (On-Device Training & Persistence)**: Implement `anomaly_detector` (baseline collection, on-device Adam training, LittleFS/NVS save/load, Serial CLI).
- **Phase 4 (Wi-Fi, MQTT, OTA & Python Tools)**: Add Wi-Fi/MQTT telemetry, OTA partition support, Python visualization/dataset validation tools (`tools/`).

---

## 4. Three-Tier Test Plan

### Tier 1: Host Tests (Local `gcc` / `pytest` before pushing)
- `test_tinytrain_ae`: Verify `tt_forward_linear` + `tt_accum_grad_mse` + `tt_adam_step` converges on synthetic 16-D normal data and produces higher MSE on anomalous data; verify `tt_save`/`tt_load` round-trip.
- `test_vib_features`: Verify RMS, Peak, Std, Crest Factor, Kurtosis, and FFT dominant frequency on known sine/impulse signals.

### Tier 2: Target Tests (On-chip via `COM50` & `tools/monitor.py`)
- **Commissioning**: Boot banner `ESP32-S3 Predictive Maintenance Ready` printed cleanly.
- **Sensor Sanity**: MPU6050 WHO_AM_I (`0x68`) verified; non-zero accel & I2S audio samples logged.
- **On-Device Training**: Collecting healthy samples and running `train` decreases MSE loss; `save` and `load` across reboot restores identical weights and anomaly scores.
- **Non-Blocking**: Sensor sample rate remains stable during active `train_task`.

### Tier 3: Manual Acceptance Tests (User-in-the-loop)
- Connect to Wi-Fi `Nsl` and verify MQTT telemetry messages on broker.
- Physical motor/fan test: train on normal operation, introduce imbalance/tap anomaly, and verify warning/critical threshold triggers.
