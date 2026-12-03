#include "anomaly_detector.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static const int AD_SIZES[5] = { VF_NUM_FEATURES, 16, 8, 16, VF_NUM_FEATURES };
static const int AD_N_LAYERS = 4;

int ad_init(anomaly_detector_t *ad, uint32_t seed) {
    memset(ad, 0, sizeof(*ad));
    ad->seed = seed ? seed : 0x13572468u;
    vf_norm_init(&ad->norm);
    if (tt_net_init(&ad->net, AD_SIZES, AD_N_LAYERS, ad->seed) != 0) return -1;
    if (tt_ws_init(&ad->ws, &ad->net) != 0) {
        tt_net_free(&ad->net);
        return -2;
    }
    if (tt_adam_init(&ad->opt, ad->net.n_params, AD_LR) != 0) {
        tt_ws_free(&ad->ws);
        tt_net_free(&ad->net);
        return -3;
    }
    ad->grad = (float *)calloc(ad->net.n_params, sizeof(float));
    if (!ad->grad) {
        tt_adam_free(&ad->opt);
        tt_ws_free(&ad->ws);
        tt_net_free(&ad->net);
        return -4;
    }
    ad->warn_thresh = 0.5f;
    ad->crit_thresh = 1.5f;
    ad->idle_thresh = 0.015f;
    return 0;
}

void ad_free(anomaly_detector_t *ad) {
    free(ad->grad); ad->grad = NULL;
    tt_adam_free(&ad->opt);
    tt_ws_free(&ad->ws);
    tt_net_free(&ad->net);
}

void ad_reset(anomaly_detector_t *ad) {
    ad->n_samples = 0;
    ad->adapt_cursor = 0;
    ad->epochs_trained = 0;
    ad->last_loss = 0.0f;
    ad->baseline_mean_mse = 0.0f;
    ad->baseline_std_mse = 0.0f;
    vf_norm_init(&ad->norm);
    tt_net_reinit(&ad->net, ad->seed);
    tt_adam_reset(&ad->opt);
}

int ad_add_healthy_sample(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES]) {
    if (ad->n_samples >= AD_MAX_SAMPLES) return -1;
    memcpy(ad->data[ad->n_samples], raw_feat, sizeof(float) * VF_NUM_FEATURES);
    vf_norm_update(&ad->norm, raw_feat);
    ad->n_samples++;
    vf_norm_finalize(&ad->norm);
    return ad->n_samples;
}

float ad_train_epoch(anomaly_detector_t *ad) {
    if (ad->n_samples < 2) return -1.0f;
    vf_norm_finalize(&ad->norm);

    int idx[AD_MAX_SAMPLES];
    for (int i = 0; i < ad->n_samples; i++) idx[i] = i;

    tt_rng rng;
    tt_rng_seed(&rng, ad->seed + (uint32_t)ad->epochs_trained * 2654435761u);
    for (int i = ad->n_samples - 1; i > 0; i--) {
        int j = (int)(tt_rng_u32(&rng) % (uint32_t)(i + 1));
        int tmp = idx[i]; idx[i] = idx[j]; idx[j] = tmp;
    }

    float total_loss = 0.0f;
    int pos = 0;
    while (pos < ad->n_samples) {
        int bsz = ad->n_samples - pos;
        if (bsz > AD_BATCH_SIZE) bsz = AD_BATCH_SIZE;
        memset(ad->grad, 0, ad->net.n_params * sizeof(float));
        for (int b = 0; b < bsz; b++) {
            float norm_x[VF_NUM_FEATURES];
            vf_norm_apply(&ad->norm, ad->data[idx[pos + b]], norm_x);
            memcpy(ad->ws.x, norm_x, sizeof(norm_x));
            total_loss += tt_accum_grad_mse(&ad->net, &ad->ws, norm_x, ad->grad);
        }
        tt_adam_step(&ad->opt, ad->net.params, ad->grad, 1.0f / (float)bsz);
        pos += bsz;
    }

    ad->epochs_trained++;
    ad->last_loss = total_loss / (float)ad->n_samples;
    return ad->last_loss;
}

void ad_calibrate_thresholds(anomaly_detector_t *ad) {
    if (ad->n_samples < 2) return;
    double sum = 0.0, sum_sq = 0.0;
    float errs[AD_MAX_SAMPLES];
    for (int i = 0; i < ad->n_samples; i++) {
        float norm_x[VF_NUM_FEATURES];
        vf_norm_apply(&ad->norm, ad->data[i], norm_x);
        memcpy(ad->ws.x, norm_x, sizeof(norm_x));
        const float *y = tt_forward_linear(&ad->net, &ad->ws);
        float mse = 0.0f;
        for (int f = 0; f < VF_NUM_FEATURES; f++) {
            float d = y[f] - norm_x[f];
            mse += d * d;
        }
        mse /= (float)VF_NUM_FEATURES;
        errs[i] = mse;
        sum += mse;
    }
    float mean = (float)(sum / (double)ad->n_samples);
    for (int i = 0; i < ad->n_samples; i++) {
        double d = (double)errs[i] - (double)mean;
        sum_sq += d * d;
    }
    float std = sqrtf((float)(sum_sq / (double)(ad->n_samples - 1)));
    ad->baseline_mean_mse = mean;
    ad->baseline_std_mse = std;

    float min_margin = mean * 1.0f + 0.15f;
    float w_margin = (4.0f * std > min_margin) ? 4.0f * std : min_margin;
    float c_margin = (7.0f * std > 2.0f * min_margin) ? 7.0f * std : 2.0f * min_margin;
    ad->warn_thresh = mean + w_margin;
    ad->crit_thresh = mean + c_margin;
}

void ad_set_thresholds(anomaly_detector_t *ad, float warn_thresh, float crit_thresh) {
    ad->warn_thresh = warn_thresh;
    ad->crit_thresh = (crit_thresh >= warn_thresh) ? crit_thresh : (warn_thresh * 2.0f);
}

void ad_set_idle_threshold(anomaly_detector_t *ad, float idle_ac_g) {
    ad->idle_thresh = (idle_ac_g >= 0.0f) ? idle_ac_g : 0.0f;
}

void ad_adapt_push(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES]) {
    if (ad->n_samples < 4) return;
    if (ad->n_samples < AD_MAX_SAMPLES) {
        memcpy(ad->data[ad->n_samples], raw_feat, sizeof(float) * VF_NUM_FEATURES);
        ad->n_samples++;
    } else {
        int start = AD_MAX_SAMPLES / 2; // preserve first half as anchor
        int span = AD_MAX_SAMPLES - start;
        int slot = start + (ad->adapt_cursor % span);
        memcpy(ad->data[slot], raw_feat, sizeof(float) * VF_NUM_FEATURES);
        ad->adapt_cursor++;
    }
}

float ad_score(anomaly_detector_t *ad, const float raw_feat[VF_NUM_FEATURES], ad_status_t *status) {
    if (ad->epochs_trained <= 0) {
        if (status) *status = AD_STATUS_UNTRAINED;
        return 0.0f;
    }
    // Dynamic AC vibration RMS across X, Y, Z (feature indices 2, 7, 12 = stddev)
    float ac_rms = sqrtf(raw_feat[2] * raw_feat[2] +
                         raw_feat[7] * raw_feat[7] +
                         raw_feat[12] * raw_feat[12]);
    if (ad->idle_thresh > 0.0f && ac_rms < ad->idle_thresh) {
        if (status) *status = AD_STATUS_IDLE;
        return 0.0f;
    }
    float norm_x[VF_NUM_FEATURES];
    vf_norm_apply(&ad->norm, raw_feat, norm_x);
    memcpy(ad->ws.x, norm_x, sizeof(norm_x));
    const float *y = tt_forward_linear(&ad->net, &ad->ws);
    float mse = 0.0f;
    for (int f = 0; f < VF_NUM_FEATURES; f++) {
        float d = y[f] - norm_x[f];
        mse += d * d;
    }
    mse /= (float)VF_NUM_FEATURES;

    if (status) {
        if (mse >= ad->crit_thresh) *status = AD_STATUS_CRITICAL;
        else if (mse >= ad->warn_thresh) *status = AD_STATUS_WARNING;
        else *status = AD_STATUS_NORMAL;
    }
    return mse;
}

#define AD_MAGIC 0x41443031u  // "AD01"

typedef struct {
    uint32_t magic;
    int32_t  epochs_trained;
    float    baseline_mean_mse;
    float    baseline_std_mse;
    float    warn_thresh;
    float    crit_thresh;
    float    idle_thresh;
    vf_norm_t norm;
} ad_hdr_t;

size_t ad_blob_size(const anomaly_detector_t *ad) {
    return sizeof(ad_hdr_t) + tt_blob_size(&ad->net);
}

size_t ad_save(const anomaly_detector_t *ad, void *buf, size_t cap) {
    size_t need = ad_blob_size(ad);
    if (!buf || cap < need) return need;
    ad_hdr_t hdr;
    hdr.magic = AD_MAGIC;
    hdr.epochs_trained = ad->epochs_trained;
    hdr.baseline_mean_mse = ad->baseline_mean_mse;
    hdr.baseline_std_mse = ad->baseline_std_mse;
    hdr.warn_thresh = ad->warn_thresh;
    hdr.crit_thresh = ad->crit_thresh;
    hdr.idle_thresh = ad->idle_thresh;
    hdr.norm = ad->norm;
    uint8_t *p = (uint8_t *)buf;
    memcpy(p, &hdr, sizeof(hdr));
    p += sizeof(hdr);
    tt_save(&ad->net, p, cap - sizeof(hdr));
    return need;
}

int ad_load(anomaly_detector_t *ad, const void *buf, size_t len) {
    if (len < sizeof(ad_hdr_t)) return -1;
    ad_hdr_t hdr;
    const uint8_t *p = (const uint8_t *)buf;
    memcpy(&hdr, p, sizeof(hdr));
    if (hdr.magic != AD_MAGIC) return -2;
    p += sizeof(hdr);
    if (tt_load(&ad->net, p, len - sizeof(hdr)) != 0) return -3;
    ad->epochs_trained = hdr.epochs_trained;
    ad->baseline_mean_mse = hdr.baseline_mean_mse;
    ad->baseline_std_mse = hdr.baseline_std_mse;
    ad->warn_thresh = hdr.warn_thresh;
    ad->crit_thresh = hdr.crit_thresh;
    ad->idle_thresh = hdr.idle_thresh;
    ad->norm = hdr.norm;
    return 0;
}
