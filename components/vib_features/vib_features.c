#include "vib_features.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void vf_window_reset(vf_window_t *w) {
    memset(w, 0, sizeof(*w));
}

void vf_window_push_audio(vf_window_t *w, const float *pcm, size_t n) {
    // Simple 1-pole lowpass at ~1 kHz (fs=16 kHz -> alpha ~= 0.32) to separate low/high energy
    const float alpha = 0.32f;
    float prev = w->aud_prev;
    float lp = w->aud_lp_state;
    for (size_t i = 0; i < n; i++) {
        float s = pcm[i];
        float abs_s = fabsf(s);
        w->aud_sum_sq += (double)s * (double)s;
        if (abs_s > w->aud_peak) w->aud_peak = abs_s;
        if ((w->aud_count + i) > 0 && ((prev >= 0.0f && s < 0.0f) || (prev < 0.0f && s >= 0.0f))) {
            w->aud_zcr++;
        }
        prev = s;
        lp = lp + alpha * (s - lp);
        float hp = s - lp;
        w->aud_low_energy += lp * lp;
        w->aud_high_energy += hp * hp;
    }
    w->aud_prev = prev;
    w->aud_lp_state = lp;
    w->aud_count += (uint32_t)n;
}

void vf_compute_axis_stats(const float *x, int n, vf_axis_stats_t *out) {
    double sum = 0.0, sum_sq = 0.0;
    float peak = 0.0f;
    for (int i = 0; i < n; i++) {
        float v = x[i];
        float av = fabsf(v);
        if (av > peak) peak = av;
        sum += v;
        sum_sq += (double)v * (double)v;
    }
    float mean = (float)(sum / n);
    float rms = sqrtf((float)(sum_sq / n));

    double var_sum = 0.0, m4_sum = 0.0;
    for (int i = 0; i < n; i++) {
        double d = (double)x[i] - (double)mean;
        double d2 = d * d;
        var_sum += d2;
        m4_sum += d2 * d2;
    }
    float var = (float)(var_sum / n);
    float stddev = sqrtf(var > 0.0f ? var : 0.0f);
    float crest = (rms > 1e-6f) ? (peak / rms) : 0.0f;
    float kurt = (var > 1e-10f) ? (float)((m4_sum / n) / ((double)var * (double)var)) : 0.0f;

    out->rms = rms;
    out->peak = peak;
    out->stddev = stddev;
    out->crest = crest;
    out->kurtosis = kurt;
}

static void fft_radix2(float *re, float *im, int n) {
    // Bit-reversal permutation
    int j = 0;
    for (int i = 0; i < n; i++) {
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
        int m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }
    // Butterfly stages
    for (int len = 2; len <= n; len <<= 1) {
        float ang = -2.0f * (float)M_PI / (float)len;
        float wlen_r = cosf(ang), wlen_i = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float wr = 1.0f, wi = 0.0f;
            int half = len >> 1;
            for (int k = 0; k < half; k++) {
                int u = i + k;
                int v = u + half;
                float tr = re[v] * wr - im[v] * wi;
                float ti = re[v] * wi + im[v] * wr;
                re[v] = re[u] - tr;
                im[v] = im[u] - ti;
                re[u] += tr;
                im[u] += ti;
                float next_wr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = next_wr;
            }
        }
    }
}

static void push_stats(float *dst, int *idx, const vf_axis_stats_t *s) {
    dst[(*idx)++] = s->rms;
    dst[(*idx)++] = s->peak;
    dst[(*idx)++] = s->stddev;
    dst[(*idx)++] = s->crest;
    dst[(*idx)++] = s->kurtosis;
}

void vf_extract(const vf_window_t *w, float out[VF_NUM_FEATURES]) {
    float mag[VF_VIB_SAMPLES];
    double mag_sum = 0.0;
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        float x = w->ax[i], y = w->ay[i], z = w->az[i];
        mag[i] = sqrtf(x * x + y * y + z * z);
        mag_sum += mag[i];
    }

    int idx = 0;
    vf_axis_stats_t st;
    vf_compute_axis_stats(w->ax, VF_VIB_SAMPLES, &st); push_stats(out, &idx, &st);
    vf_compute_axis_stats(w->ay, VF_VIB_SAMPLES, &st); push_stats(out, &idx, &st);
    vf_compute_axis_stats(w->az, VF_VIB_SAMPLES, &st); push_stats(out, &idx, &st);
    vf_compute_axis_stats(mag,   VF_VIB_SAMPLES, &st); push_stats(out, &idx, &st);

    // Frequency domain on DC-removed Hann-windowed magnitude
    float re[VF_VIB_SAMPLES], im[VF_VIB_SAMPLES];
    float mag_mean = (float)(mag_sum / VF_VIB_SAMPLES);
    for (int i = 0; i < VF_VIB_SAMPLES; i++) {
        float hann = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * i / (VF_VIB_SAMPLES - 1)));
        re[i] = (mag[i] - mag_mean) * hann;
        im[i] = 0.0f;
    }
    fft_radix2(re, im, VF_VIB_SAMPLES);

    const int half = VF_VIB_SAMPLES / 2; // bins 1..127 (DC excluded)
    float psd[VF_VIB_SAMPLES / 2];
    float total_power = 0.0f;
    int dom_bin = 1;
    float dom_val = -1.0f;
    for (int k = 1; k < half; k++) {
        float p = (re[k] * re[k] + im[k] * im[k]) / (float)VF_VIB_SAMPLES;
        psd[k] = p;
        total_power += p;
        if (p > dom_val) {
            dom_val = p;
            dom_bin = k;
        }
    }

    // 4 spectral bands across bins 1..127
    float bands[VF_NUM_BANDS] = {0};
    int band_edges[VF_NUM_BANDS + 1] = {1, 26, 52, 90, half};
    for (int b = 0; b < VF_NUM_BANDS; b++) {
        float sum_b = 0.0f;
        for (int k = band_edges[b]; k < band_edges[b + 1]; k++) sum_b += psd[k];
        bands[b] = log1pf(sum_b);
        out[idx++] = bands[b];
    }

    float dom_freq = (float)dom_bin * (VF_VIB_FS / (float)VF_VIB_SAMPLES);
    out[idx++] = dom_freq / (VF_VIB_FS * 0.5f); // normalized [0, 1]

    // Spectral entropy
    float entropy = 0.0f;
    if (total_power > 1e-12f) {
        for (int k = 1; k < half; k++) {
            float pk = psd[k] / total_power;
            if (pk > 1e-12f) entropy -= pk * logf(pk);
        }
        entropy /= logf((float)(half - 1));
    }
    out[idx++] = entropy;

    // 6 acoustic features
    if (w->aud_count > 0) {
        float a_rms = sqrtf((float)(w->aud_sum_sq / (double)w->aud_count));
        float a_peak = w->aud_peak;
        float a_crest = (a_rms > 1e-6f) ? (a_peak / a_rms) : 0.0f;
        float a_zcr = (float)w->aud_zcr / (float)w->aud_count;
        float a_low = log1pf(w->aud_low_energy / (float)w->aud_count * 1000.0f);
        float a_high = log1pf(w->aud_high_energy / (float)w->aud_count * 1000.0f);
        out[idx++] = a_rms;
        out[idx++] = a_peak;
        out[idx++] = a_crest;
        out[idx++] = a_zcr;
        out[idx++] = a_low;
        out[idx++] = a_high;
    } else {
        for (int i = 0; i < 6; i++) out[idx++] = 0.0f;
    }
}

void vf_norm_init(vf_norm_t *n) {
    memset(n, 0, sizeof(*n));
    for (int i = 0; i < VF_NUM_FEATURES; i++) n->std[i] = 1.0f;
}

void vf_norm_update(vf_norm_t *n, const float feat[VF_NUM_FEATURES]) {
    n->count++;
    float inv = 1.0f / (float)n->count;
    for (int i = 0; i < VF_NUM_FEATURES; i++) {
        float delta = feat[i] - n->mean[i];
        n->mean[i] += delta * inv;
        float delta2 = feat[i] - n->mean[i];
        n->m2[i] += delta * delta2;
    }
}

void vf_norm_finalize(vf_norm_t *n) {
    if (n->count < 2) {
        for (int i = 0; i < VF_NUM_FEATURES; i++) n->std[i] = 1.0f;
        return;
    }
    for (int i = 0; i < VF_NUM_FEATURES; i++) {
        float v = n->m2[i] / (float)(n->count - 1);
        float s = sqrtf(v > 0.0f ? v : 0.0f);
        n->std[i] = (s > 1e-4f) ? s : 1e-4f;
    }
}

void vf_norm_apply(const vf_norm_t *n, const float in[VF_NUM_FEATURES], float out[VF_NUM_FEATURES]) {
    for (int i = 0; i < VF_NUM_FEATURES; i++) {
        float s = (n->std[i] > 1e-4f) ? n->std[i] : 1e-4f;
        float z = (in[i] - n->mean[i]) / s;
        if (z > 10.0f) z = 10.0f;
        if (z < -10.0f) z = -10.0f;
        out[i] = z;
    }
}
