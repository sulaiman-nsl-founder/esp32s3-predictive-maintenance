#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tinytrain.h"
#include "vib_features.h"
#include "anomaly_detector.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void test_vib_features(void) {
    vf_window_t w;
    vf_window_reset(&w);

    // 62.5 Hz sine wave on X (8 samples/cycle -> exact peak=1.0, 32 full cycles in 256 samples)
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        float t = (float)i / VF_VIB_FS;
        w.ax[i] = sinf(2.0f * (float)M_PI * 62.5f * t);
        w.ay[i] = 0.1f;
        w.az[i] = 1.0f;
    }

    // Synthetic 1 kHz audio chunk
    float aud[512];
    for (int i = 0; i < 512; i++) {
        aud[i] = 0.25f * sinf(2.0f * (float)M_PI * 1000.0f * (float)i / VF_AUD_FS);
    }
    vf_window_push_audio(&w, aud, 512);

    vf_axis_stats_t st;
    vf_compute_axis_stats(w.ax, VF_VIB_SAMPLES, &st);
    assert(fabsf(st.peak - 1.0f) < 0.02f);
    assert(fabsf(st.rms - 0.7071f) < 0.02f);
    assert(fabsf(st.crest - 1.4142f) < 0.05f);
    assert(fabsf(st.kurtosis - 1.5f) < 0.1f); // sine kurtosis is 1.5

    float feat[VF_NUM_FEATURES];
    vf_extract(&w, feat);
    // All features should be finite
    for (int i = 0; i < VF_NUM_FEATURES; i++) {
        assert(isfinite(feat[i]));
    }
    // Acoustic RMS should be ~0.25 * 0.7071 = 0.1768
    assert(fabsf(feat[26] - 0.1768f) < 0.02f);
    printf("[PASS] test_vib_features\n");
}

static void test_anomaly_detector_and_persistence(void) {
    anomaly_detector_t ad;
    assert(ad_init(&ad, 42) == 0);

    // Generate 30 healthy windows (50 Hz nominal motor vibration + quiet hum)
    vf_window_t w;
    for (int s = 0; s < 30; s++) {
        vf_window_reset(&w);
        float phase = 0.2f * (float)s;
        for (int i = 0; i < VF_VIB_SAMPLES; i++) {
            float t = (float)i / VF_VIB_FS;
            float noise = 0.02f * sinf(173.0f * t + (float)s);
            w.ax[i] = 0.30f * sinf(2.0f * (float)M_PI * 50.0f * t + phase) + noise;
            w.ay[i] = 0.20f * cosf(2.0f * (float)M_PI * 50.0f * t + phase) + noise;
            w.az[i] = 1.00f + 0.05f * sinf(2.0f * (float)M_PI * 100.0f * t);
        }
        float aud[256];
        for (int i = 0; i < 256; i++) {
            aud[i] = 0.05f * sinf(2.0f * (float)M_PI * 200.0f * (float)i / VF_AUD_FS);
        }
        vf_window_push_audio(&w, aud, 256);

        float feat[VF_NUM_FEATURES];
        vf_extract(&w, feat);
        assert(ad_add_healthy_sample(&ad, feat) == s + 1);
    }

    float first_loss = ad_train_epoch(&ad);
    float last_loss = first_loss;
    for (int e = 1; e < 60; e++) {
        last_loss = ad_train_epoch(&ad);
    }
    assert(last_loss < first_loss * 0.5f);
    ad_calibrate_thresholds(&ad);

    // Score a healthy sample (same nominal operating regime, unseen phase)
    vf_window_reset(&w);
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        float t = (float)i / VF_VIB_FS;
        float noise = 0.02f * sinf(173.0f * t + 99.0f);
        w.ax[i] = 0.30f * sinf(2.0f * (float)M_PI * 50.0f * t + 1.1f) + noise;
        w.ay[i] = 0.20f * cosf(2.0f * (float)M_PI * 50.0f * t + 1.1f) + noise;
        w.az[i] = 1.00f + 0.05f * sinf(2.0f * (float)M_PI * 100.0f * t);
    }
    float aud_h[256];
    for (int i = 0; i < 256; i++) aud_h[i] = 0.05f * sinf(2.0f * (float)M_PI * 200.0f * (float)i / VF_AUD_FS);
    vf_window_push_audio(&w, aud_h, 256);

    float healthy_feat[VF_NUM_FEATURES];
    vf_extract(&w, healthy_feat);
    ad_status_t st_h = AD_STATUS_UNTRAINED;
    float mse_h = ad_score(&ad, healthy_feat, &st_h);

    // Score an anomalous sample (bearing impact spike + high-freq chatter)
    vf_window_reset(&w);
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        float t = (float)i / VF_VIB_FS;
        float spike = (i % 32 == 0) ? 2.5f : 0.0f;
        w.ax[i] = 1.20f * sinf(2.0f * (float)M_PI * 165.0f * t) + spike;
        w.ay[i] = 0.90f * sinf(2.0f * (float)M_PI * 190.0f * t);
        w.az[i] = 1.00f + 0.60f * sinf(2.0f * (float)M_PI * 210.0f * t);
    }
    float aud_a[256];
    for (int i = 0; i < 256; i++) aud_a[i] = 0.60f * sinf(2.0f * (float)M_PI * 3500.0f * (float)i / VF_AUD_FS);
    vf_window_push_audio(&w, aud_a, 256);

    float anom_feat[VF_NUM_FEATURES];
    vf_extract(&w, anom_feat);
    ad_status_t st_a = AD_STATUS_UNTRAINED;
    float mse_a = ad_score(&ad, anom_feat, &st_a);

    printf("  healthy_mse=%.4f (status=%d), anom_mse=%.4f (status=%d)\n", mse_h, st_h, mse_a, st_a);
    assert(mse_a > mse_h * 5.0f);
    assert(st_h == AD_STATUS_NORMAL);
    assert(st_a == AD_STATUS_CRITICAL);

    // Score a stopped-motor (IDLE) window
    vf_window_reset(&w);
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        w.ax[i] = 0.0f; w.ay[i] = 0.0f; w.az[i] = 1.0f;
    }
    float idle_feat[VF_NUM_FEATURES];
    vf_extract(&w, idle_feat);
    ad_status_t st_idle = AD_STATUS_UNTRAINED;
    ad_score(&ad, idle_feat, &st_idle);
    assert(st_idle == AD_STATUS_IDLE);

    // Save & Load round-trip
    size_t sz = ad_blob_size(&ad);
    void *buf = malloc(sz);
    assert(buf != NULL);
    assert(ad_save(&ad, buf, sz) == sz);

    anomaly_detector_t ad2;
    assert(ad_init(&ad2, 999) == 0);
    assert(ad_load(&ad2, buf, sz) == 0);
    ad_status_t st_a2 = AD_STATUS_UNTRAINED;
    float mse_a2 = ad_score(&ad2, anom_feat, &st_a2);
    assert(fabsf(mse_a2 - mse_a) < 1e-6f);
    assert(st_a2 == st_a);

    free(buf);
    ad_free(&ad2);
    ad_free(&ad);
    printf("[PASS] test_anomaly_detector_and_persistence\n");
}

int main(void) {
    test_vib_features();
    test_anomaly_detector_and_persistence();
    printf("ALL HOST TESTS PASSED\n");
    return 0;
}
