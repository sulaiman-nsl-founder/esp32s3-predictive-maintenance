#!/usr/bin/env python3
"""
Validate vibration feature normalization and autoencoder anomaly detection
on synthetic healthy vs. faulty motor datasets.
"""
import numpy as np


def extract_features(ax: np.ndarray, ay: np.ndarray, az: np.ndarray, fs: float = 500.0) -> np.ndarray:
    mag = np.sqrt(ax ** 2 + ay ** 2 + az ** 2)
    feats = []
    for arr in (ax, ay, az, mag):
        rms = np.sqrt(np.mean(arr ** 2))
        peak = np.max(np.abs(arr))
        std = np.std(arr)
        crest = peak / rms if rms > 1e-6 else 0.0
        kurt = np.mean(((arr - np.mean(arr)) / (std + 1e-9)) ** 4)
        feats.extend([rms, peak, std, crest, kurt])

    ac = (mag - np.mean(mag)) * np.hanning(len(mag))
    psd = (np.abs(np.fft.rfft(ac)) ** 2) / len(mag)
    psd = psd[1:]  # exclude DC
    edges = [0, 25, 51, 89, len(psd)]
    for i in range(4):
        feats.append(float(np.log1p(np.sum(psd[edges[i]:edges[i + 1]]))))
    dom_hz = (np.argmax(psd) + 1) * (fs / len(mag))
    feats.append(float(dom_hz / (fs * 0.5)))
    p = psd / (np.sum(psd) + 1e-12)
    p = p[p > 1e-12]
    entropy = float(-np.sum(p * np.log(p)) / np.log(len(psd)))
    feats.append(entropy)
    return np.array(feats, dtype=np.float32)


def main():
    rng = np.random.default_rng(42)
    fs = 500.0
    t = np.arange(256) / fs

    def make_batch(n: int, faulty: bool) -> np.ndarray:
        rows = []
        for _ in range(n):
            ph = rng.uniform(0, 2 * np.pi)
            if not faulty:
                ax = 0.30 * np.sin(2 * np.pi * 50 * t + ph) + 0.02 * rng.standard_normal(256)
                ay = 0.20 * np.cos(2 * np.pi * 50 * t + ph) + 0.02 * rng.standard_normal(256)
                az = 1.00 + 0.05 * np.sin(2 * np.pi * 100 * t) + 0.02 * rng.standard_normal(256)
            else:
                spikes = np.zeros(256)
                spikes[::32] = rng.uniform(1.5, 2.5, size=8)
                ax = 1.10 * np.sin(2 * np.pi * 165 * t + ph) + spikes
                ay = 0.85 * np.sin(2 * np.pi * 190 * t) + 0.1 * rng.standard_normal(256)
                az = 1.00 + 0.50 * np.sin(2 * np.pi * 210 * t)
            rows.append(extract_features(ax, ay, az, fs))
        return np.stack(rows)

    healthy_train = make_batch(40, faulty=False)
    healthy_test = make_batch(20, faulty=False)
    fault_test = make_batch(20, faulty=True)

    mean = healthy_train.mean(axis=0)
    std = np.maximum(healthy_train.std(axis=0, ddof=1), 1e-4)

    def norm(x):
        return np.clip((x - mean) / std, -10.0, 10.0)

    # Simple numpy 26-8-26 linear/tanh check to validate dataset separability
    X_tr = norm(healthy_train)
    U, S, Vt = np.linalg.svd(X_tr, full_matrices=False)
    W = Vt[:8]  # 8-dim bottleneck subspace

    def recon_mse(X):
        Z = norm(X)
        proj = (Z @ W.T) @ W
        return np.mean((Z - proj) ** 2, axis=1)

    h_mse = recon_mse(healthy_test)
    f_mse = recon_mse(fault_test)
    print(f"Healthy test MSE: mean={h_mse.mean():.4f} max={h_mse.max():.4f}")
    print(f"Faulty  test MSE: mean={f_mse.mean():.4f} min={f_mse.min():.4f}")
    assert f_mse.min() > h_mse.max() * 5.0, "Insufficient separation!"
    print("[PASS] Dataset normalization and anomaly separability verified.")


if __name__ == "__main__":
    main()
