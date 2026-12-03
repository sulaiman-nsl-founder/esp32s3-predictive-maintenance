// anomaly_detector: on-device autoencoder anomaly detector built on tinytrain.
// Pure C99 (host-testable, no ESP-IDF dependencies).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "tinytrain.h"
#include "vib_features.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AD_MAX_SAMPLES   128
#define AD_BATCH_SIZE    16
#define AD_LR            0.003f

typedef enum {
    AD_STATUS_UNTRAINED = 0,
    AD_STATUS_NORMAL    = 1,
    AD_STATUS_WARNING   = 2,
    AD_STATUS_CRITICAL  = 3,
    AD_STATUS_IDLE      = 4
} ad_status_t;

typedef struct {
    float       data[AD_MAX_SAMPLES][VF_NUM_FEATURES];
    int         n_samples;
    int         adapt_cursor;
    vf_norm_t   norm;
    tt_net      net;
    tt_ws       ws;
    tt_adam     opt;
    float      *grad;
    int         epochs_trained;
    float       last_loss;
    float       baseline_mean_mse;
    float       baseline_std_mse;
    float       warn_thresh;
    float       crit_thresh;
    float       idle_thresh;
    uint32_t    seed;
} anomaly_detector_t;

int  ad_init(anomaly_detector_t *ad, uint32_t seed);
void ad_free(anomaly_detector_t *ad);
void ad_reset(anomaly_detector_t *ad);

// Add a raw (unnormalized) feature vector to the healthy training buffer.
// Returns total sample count, or -1 if full.
int  ad_add_healthy_sample(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES]);

// Run a single training epoch over the collected healthy samples.
// Returns epoch MSE loss, or -1.0f if < 2 samples.
float ad_train_epoch(anomaly_detector_t *ad);

// Compute baseline MSE statistics across healthy samples and auto-set thresholds
// (warn = mean + 3*std, crit = mean + 6*std, with minimum safety floors).
void ad_calibrate_thresholds(anomaly_detector_t *ad);

void ad_set_thresholds(anomaly_detector_t *ad, float warn_thresh, float crit_thresh);
void ad_set_idle_threshold(anomaly_detector_t *ad, float idle_ac_g);

// Safely mix a confirmed healthy window into the aging replay buffer
// (preserves the first half of the original baseline).
void ad_adapt_push(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES]);

// Score a raw feature vector. Returns MSE reconstruction error and sets *status.
float ad_score(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES], ad_status_t *status);

// Serialize/deserialize weights, normalization stats, and thresholds.
size_t ad_blob_size(const anomaly_detector_t *ad);
size_t ad_save(const anomaly_detector_t *ad, void *buf, size_t cap);
int    ad_load(anomaly_detector_t *ad, const void *buf, size_t len);

#ifdef __cplusplus
}
#endif
