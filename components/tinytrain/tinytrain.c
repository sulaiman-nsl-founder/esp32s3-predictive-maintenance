#include "tinytrain.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------- RNG
void tt_rng_seed(tt_rng *r, uint32_t seed) { r->s = seed ? seed : 0x9E3779B9u; }

uint32_t tt_rng_u32(tt_rng *r) {  // xorshift32
    uint32_t x = r->s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return r->s = x;
}

float tt_rng_uniform(tt_rng *r) { return (tt_rng_u32(r) >> 8) * (1.0f / 16777216.0f); }

float tt_rng_normal(tt_rng *r) {  // Box-Muller, one value per call
    float u1 = tt_rng_uniform(r), u2 = tt_rng_uniform(r);
    if (u1 < 1e-7f) u1 = 1e-7f;
    return sqrtf(-2.0f * logf(u1)) * cosf(6.28318530718f * u2);
}

// ---------------------------------------------------------------- net
size_t tt_param_count(const int *sizes, int n_layers) {
    size_t n = 0;
    for (int l = 0; l < n_layers; l++) n += (size_t)sizes[l + 1] * sizes[l] + sizes[l + 1];
    return n;
}

size_t tt_macs_forward(const tt_net *net) {
    size_t n = 0;
    for (int l = 0; l < net->n_layers; l++) n += (size_t)net->sizes[l + 1] * net->sizes[l];
    return n;
}

void tt_net_reinit(tt_net *net, uint32_t seed) {
    tt_rng r; tt_rng_seed(&r, seed);
    for (int l = 0; l < net->n_layers; l++) {
        int in = net->sizes[l], out = net->sizes[l + 1];
        float std = sqrtf(2.0f / (float)in);   // He init for ReLU
        for (int i = 0; i < out * in; i++) net->W[l][i] = std * tt_rng_normal(&r);
        for (int i = 0; i < out; i++) net->b[l][i] = 0.0f;
    }
}

int tt_net_init(tt_net *net, const int *sizes, int n_layers, uint32_t seed) {
    if (n_layers < 1 || n_layers > TT_MAX_LAYERS) return -1;
    memset(net, 0, sizeof(*net));
    net->n_layers = n_layers;
    memcpy(net->sizes, sizes, sizeof(int) * (n_layers + 1));
    net->n_params = tt_param_count(sizes, n_layers);
    net->params = (float *)malloc(net->n_params * sizeof(float));
    if (!net->params) return -2;
    size_t off = 0;
    net->max_width = 0;
    for (int l = 0; l <= n_layers; l++) if (sizes[l] > net->max_width) net->max_width = sizes[l];
    for (int l = 0; l < n_layers; l++) {
        net->w_off[l] = off; net->W[l] = net->params + off; off += (size_t)sizes[l + 1] * sizes[l];
        net->b_off[l] = off; net->b[l] = net->params + off; off += sizes[l + 1];
    }
    tt_net_reinit(net, seed);
    return 0;
}

void tt_net_free(tt_net *net) { free(net->params); net->params = NULL; }

int tt_ws_init(tt_ws *ws, const tt_net *net) {
    memset(ws, 0, sizeof(*ws));
    size_t total = 0;
    for (int l = 0; l <= net->n_layers; l++) total += net->sizes[l];
    total += 2 * (size_t)net->max_width;
    float *mem = (float *)calloc(total, sizeof(float));
    if (!mem) return -1;
    for (int l = 0; l <= net->n_layers; l++) { ws->act[l] = mem; mem += net->sizes[l]; }
    ws->x = ws->act[0];
    ws->delta[0] = mem; mem += net->max_width;
    ws->delta[1] = mem;
    return 0;
}

void tt_ws_free(tt_ws *ws) { free(ws->act[0]); memset(ws, 0, sizeof(*ws)); }

void tt_load_u8(tt_ws *ws, const tt_net *net, const uint8_t *src, float scale, float offset) {
    for (int i = 0; i < net->sizes[0]; i++) ws->x[i] = src[i] * scale + offset;
}

int tt_argmax(const float *v, int n) {
    int best = 0;
    for (int i = 1; i < n; i++) if (v[i] > v[best]) best = i;
    return best;
}

// Shared linear/ReLU forward pass without final softmax.
const float *tt_forward_linear(const tt_net *net, tt_ws *ws) {
    const int L = net->n_layers;
    for (int l = 0; l < L; l++) {
        const int in = net->sizes[l], out = net->sizes[l + 1];
        const float *a = ws->act[l];
        float *z = ws->act[l + 1];
        const float *W = net->W[l], *b = net->b[l];
        for (int o = 0; o < out; o++) {
            const float *w = W + (size_t)o * in;
            float s = b[o];
            for (int i = 0; i < in; i++) s += w[i] * a[i];
            z[o] = (l < L - 1 && s < 0.0f) ? 0.0f : s;   // ReLU on hidden layers
        }
    }
    return ws->act[L];
}

// The whole inference engine: multiply, add, throw away the negatives.
const float *tt_forward(const tt_net *net, tt_ws *ws) {
    const int L = net->n_layers;
    tt_forward_linear(net, ws);
    // softmax on the last layer, in place
    float *p = ws->act[L];
    const int n = net->sizes[L];
    float mx = p[0];
    for (int i = 1; i < n; i++) if (p[i] > mx) mx = p[i];
    float sum = 0.0f;
    for (int i = 0; i < n; i++) { p[i] = expf(p[i] - mx); sum += p[i]; }
    for (int i = 0; i < n; i++) p[i] /= sum;
    return p;
}

static void tt_backprop_from_delta0(const tt_net *net, tt_ws *ws, float *grad) {
    const int L = net->n_layers;
    int cur = 0;
    for (int l = L - 1; l >= 0; l--) {
        const int in = net->sizes[l], out = net->sizes[l + 1];
        const float *a = ws->act[l];
        const float *W = net->W[l];
        float *gW = grad + net->w_off[l];
        float *gb = grad + net->b_off[l];
        const float *d = ws->delta[cur];
        // weight and bias gradients: outer product delta x activation
        for (int o = 0; o < out; o++) {
            const float dv = d[o];
            gb[o] += dv;
            if (dv == 0.0f) continue;          // dead ReLU: nothing to add
            float *g = gW + (size_t)o * in;
            for (int i = 0; i < in; i++) g[i] += dv * a[i];
        }
        if (l == 0) break;
        // propagate delta to the previous layer: W^T delta, masked by ReLU
        float *dn = ws->delta[cur ^ 1];
        for (int i = 0; i < in; i++) dn[i] = 0.0f;
        for (int o = 0; o < out; o++) {
            const float dv = d[o];
            if (dv == 0.0f) continue;
            const float *w = W + (size_t)o * in;
            for (int i = 0; i < in; i++) dn[i] += w[i] * dv;
        }
        for (int i = 0; i < in; i++) if (a[i] <= 0.0f) dn[i] = 0.0f;
        cur ^= 1;
    }
}

float tt_accum_grad(const tt_net *net, tt_ws *ws, int label, float *grad, int *pred) {
    const int L = net->n_layers;
    const float *p = tt_forward(net, ws);
    const int n_out = net->sizes[L];
    if (pred) *pred = tt_argmax(p, n_out);
    float pl = p[label] > 1e-12f ? p[label] : 1e-12f;
    float loss = -logf(pl);

    // dLoss/dlogits = p - onehot
    float *d = ws->delta[0];
    for (int i = 0; i < n_out; i++) d[i] = p[i] - (i == label ? 1.0f : 0.0f);

    tt_backprop_from_delta0(net, ws, grad);
    return loss;
}

float tt_accum_grad_mse(const tt_net *net, tt_ws *ws, const float *target, float *grad) {
    const int L = net->n_layers;
    const float *y = tt_forward_linear(net, ws);
    const int n_out = net->sizes[L];
    const float inv_n = 1.0f / (float)n_out;
    float loss = 0.0f;
    float *d = ws->delta[0];
    for (int i = 0; i < n_out; i++) {
        const float err = y[i] - target[i];
        loss += err * err;
        d[i] = 2.0f * inv_n * err;
    }
    tt_backprop_from_delta0(net, ws, grad);
    return loss * inv_n;
}

// ---------------------------------------------------------------- Adam
int tt_adam_init(tt_adam *opt, size_t n, float lr) {
    opt->lr = lr; opt->beta1 = 0.9f; opt->beta2 = 0.999f; opt->eps = 1e-8f;
    opt->n = n; opt->t = 0;
    opt->m = (float *)calloc(n, sizeof(float));
    opt->v = (float *)calloc(n, sizeof(float));
    return (opt->m && opt->v) ? 0 : -1;
}

void tt_adam_free(tt_adam *opt) { free(opt->m); free(opt->v); opt->m = opt->v = NULL; }

void tt_adam_reset(tt_adam *opt) {
    memset(opt->m, 0, opt->n * sizeof(float));
    memset(opt->v, 0, opt->n * sizeof(float));
    opt->t = 0;
}

void tt_adam_step(tt_adam *opt, float *params, const float *grad, float scale) {
    opt->t++;
    const float b1 = opt->beta1, b2 = opt->beta2;
    const float c1 = 1.0f - powf(b1, (float)opt->t);
    const float c2 = 1.0f - powf(b2, (float)opt->t);
    const float step = opt->lr * sqrtf(c2) / c1;   // bias correction folded in
    for (size_t i = 0; i < opt->n; i++) {
        const float g = grad[i] * scale;
        opt->m[i] = b1 * opt->m[i] + (1.0f - b1) * g;
        opt->v[i] = b2 * opt->v[i] + (1.0f - b2) * g * g;
        params[i] -= step * opt->m[i] / (sqrtf(opt->v[i]) + opt->eps);
    }
}

// ---------------------------------------------------------------- save/load
#define TT_MAGIC 0x54544E31u  // "TTN1"

size_t tt_blob_size(const tt_net *net) {
    return 2 * sizeof(uint32_t) + (net->n_layers + 1) * sizeof(int32_t) + net->n_params * sizeof(float);
}

size_t tt_save(const tt_net *net, void *buf, size_t cap) {
    size_t need = tt_blob_size(net);
    if (!buf || cap < need) return need;
    uint8_t *p = (uint8_t *)buf;
    uint32_t hdr[2] = { TT_MAGIC, (uint32_t)net->n_layers };
    memcpy(p, hdr, sizeof hdr); p += sizeof hdr;
    for (int l = 0; l <= net->n_layers; l++) { int32_t s = net->sizes[l]; memcpy(p, &s, 4); p += 4; }
    memcpy(p, net->params, net->n_params * sizeof(float));
    return need;
}

int tt_load(tt_net *net, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t hdr[2];
    if (len < sizeof hdr) return -1;
    memcpy(hdr, p, sizeof hdr); p += sizeof hdr;
    if (hdr[0] != TT_MAGIC || (int)hdr[1] != net->n_layers) return -2;
    for (int l = 0; l <= net->n_layers; l++) {
        int32_t s; memcpy(&s, p, 4); p += 4;
        if (s != net->sizes[l]) return -3;
    }
    if (len < tt_blob_size(net)) return -4;
    memcpy(net->params, p, net->n_params * sizeof(float));
    return 0;
}
