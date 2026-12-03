// vib_features: pure C99 vibration + acoustic feature extractor for predictive maintenance.
// Host-testable (no ESP-IDF dependencies).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VF_VIB_SAMPLES   256    // 512 ms @ 500 Hz
#define VF_VIB_FS        500.0f
#define VF_AUD_SAMPLES   1024   // processed in chunks or downsampled window summary
#define VF_AUD_FS        16000.0f
#define VF_NUM_BANDS     4
#define VF_NUM_FEATURES  32     // 4*5 time + 6 freq + 6 acoustic

typedef struct {
    float rms;
    float peak;
    float stddev;
    float crest;
    float kurtosis;
} vf_axis_stats_t;

typedef struct {
    float ax[VF_VIB_SAMPLES];
    float ay[VF_VIB_SAMPLES];
    float az[VF_VIB_SAMPLES];
    // Acoustic summary accumulators over the matching window
    double aud_sum_sq;
    float  aud_peak;
    uint32_t aud_zcr;
    uint32_t aud_count;
    float  aud_low_energy;
    float  aud_high_energy;
    float  aud_lp_state;
    float  aud_prev;
} vf_window_t;

typedef struct {
    int   count;
    float mean[VF_NUM_FEATURES];
    float m2[VF_NUM_FEATURES];
    float std[VF_NUM_FEATURES];
} vf_norm_t;

// Reset window accumulators before filling samples.
void vf_window_reset(vf_window_t *w);

// Feed a chunk of normalized [-1, 1] audio samples into the window's acoustic stats.
void vf_window_push_audio(vf_window_t *w, const float *pcm, size_t n);

// Compute 5 time-domain features for a 1D signal.
void vf_compute_axis_stats(const float *x, int n, vf_axis_stats_t *out);

// Compute full 32-element fused feature vector from vibration + acoustic window.
void vf_extract(const vf_window_t *w, float out[VF_NUM_FEATURES]);

// Online Welford normalization helpers.
void vf_norm_init(vf_norm_t *n);
void vf_norm_update(vf_norm_t *n, const float feat[VF_NUM_FEATURES]);
void vf_norm_finalize(vf_norm_t *n);
void vf_norm_apply(const vf_norm_t *n, const float in[VF_NUM_FEATURES], float out[VF_NUM_FEATURES]);

#ifdef __cplusplus
}
#endif
