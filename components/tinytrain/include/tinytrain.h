// tinytrain: a tiny float32 MLP trainer for microcontrollers.
//
// Everything is plain C99: dense layers, ReLU, softmax cross-entropy,
// backpropagation and Adam. No SIMD, no vendor libraries, so the same
// file builds on the ESP32-S3 and on a laptop (for testing).
//
// Parameters live in ONE flat float array (W1, b1, W2, b2, ...), and the
// gradients use the same layout. That makes Adam a single loop and makes
// it trivial to split a batch across two cores and add the two gradient
// buffers together afterwards.
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TT_MAX_LAYERS 6  // number of weight layers (not counting input)

typedef struct {
    int n_layers;                    // weight layers
    int sizes[TT_MAX_LAYERS + 1];    // sizes[0] = inputs, sizes[n_layers] = outputs
    size_t n_params;
    float *params;                   // flat: W1 (out x in, row-major), b1, W2, b2, ...
    float *W[TT_MAX_LAYERS];         // views into params
    float *b[TT_MAX_LAYERS];
    size_t w_off[TT_MAX_LAYERS];     // offsets of each W / b inside params
    size_t b_off[TT_MAX_LAYERS];
    int max_width;
} tt_net;

// Per-thread scratch: activations and deltas for one sample.
typedef struct {
    float *x;                        // input buffer (size sizes[0])
    float *act[TT_MAX_LAYERS + 1];   // act[0] == x, act[n_layers] == softmax probs
    float *delta[2];                 // ping-pong delta buffers
} tt_ws;

typedef struct {
    float lr, beta1, beta2, eps;
    float *m, *v;
    size_t n;
    int t;
} tt_adam;

// Deterministic RNG so the board and the laptop see the same numbers.
typedef struct { uint32_t s; } tt_rng;
void     tt_rng_seed(tt_rng *r, uint32_t seed);
uint32_t tt_rng_u32(tt_rng *r);
float    tt_rng_uniform(tt_rng *r);          // [0, 1)
float    tt_rng_normal(tt_rng *r);           // N(0, 1)

size_t tt_param_count(const int *sizes, int n_layers);
size_t tt_macs_forward(const tt_net *net);

int  tt_net_init(tt_net *net, const int *sizes, int n_layers, uint32_t seed);
void tt_net_reinit(tt_net *net, uint32_t seed);   // fresh He-initialised weights
void tt_net_free(tt_net *net);

int  tt_ws_init(tt_ws *ws, const tt_net *net);
void tt_ws_free(tt_ws *ws);

// Load uint8 input into ws->x as (v * scale + offset).
void tt_load_u8(tt_ws *ws, const tt_net *net, const uint8_t *src, float scale, float offset);

// Forward pass on ws->x. Returns the softmax probabilities (n_out floats).
const float *tt_forward(const tt_net *net, tt_ws *ws);
// Forward pass with linear output layer (for autoencoders / regression).
const float *tt_forward_linear(const tt_net *net, tt_ws *ws);
int tt_argmax(const float *v, int n);

// Forward + backward for one sample already loaded in ws->x.
// Adds this sample's gradient into grad (same layout as params) and
// returns the cross-entropy loss. If pred is non-NULL it receives argmax.
float tt_accum_grad(const tt_net *net, tt_ws *ws, int label, float *grad, int *pred);

// Forward (linear output) + backward using MSE loss against target[n_out].
// Adds this sample's gradient into grad and returns the MSE loss.
float tt_accum_grad_mse(const tt_net *net, tt_ws *ws, const float *target, float *grad);

int  tt_adam_init(tt_adam *opt, size_t n, float lr);
void tt_adam_free(tt_adam *opt);
void tt_adam_reset(tt_adam *opt);
// grad is the SUM over the batch; scale is usually 1/batch_size.
void tt_adam_step(tt_adam *opt, float *params, const float *grad, float scale);

// Simple binary blob: magic, layer sizes, params. Returns bytes written/needed.
size_t tt_blob_size(const tt_net *net);
size_t tt_save(const tt_net *net, void *buf, size_t cap);
int    tt_load(tt_net *net, const void *buf, size_t len);   // 0 on success

#ifdef __cplusplus
}
#endif
