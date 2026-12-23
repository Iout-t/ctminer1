#include "miner.h"
#include <cstdint>

#if defined(__aarch64__)
#include <arm_neon.h>
#include <pthread.h>
#include <sched.h>
#endif

const uint32_t K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

#if defined(__aarch64__)
static void pin_current_thread_to_core(int core_id) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(core_id, &cpuset);
    pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
}

static inline void sha256_dual_state_interleaved(
    const uint32_t midstate[8],
    const CryptoBlock* block_a,
    const CryptoBlock* block_b,
    uint32_t out_a[8],
    uint32_t out_b[8]) {

    uint32x4_t state_a0 = vld1q_u32(midstate);
    uint32x4_t state_a1 = vld1q_u32(midstate + 4);
    uint32x4_t state_b0 = state_a0;
    uint32x4_t state_b1 = state_a1;

    uint32x4_t w_a[4] = {
        vld1q_u32(block_a->words + 0),
        vld1q_u32(block_a->words + 4),
        vld1q_u32(block_a->words + 8),
        vld1q_u32(block_a->words + 12)
    };
    uint32x4_t w_b[4] = {
        vld1q_u32(block_b->words + 0),
        vld1q_u32(block_b->words + 4),
        vld1q_u32(block_b->words + 8),
        vld1q_u32(block_b->words + 12)
    };

    for (int round = 0; round < 16; ++round) {
        const uint32x4_t k_vec = vld1q_u32(&K[round * 4]);
        const int idx = round & 3;

        uint32x4_t wk_a = vaddq_u32(w_a[idx], k_vec);
        uint32x4_t wk_b = vaddq_u32(w_b[idx], k_vec);

        uint32x4_t tmp_a0 = state_a0;
        uint32x4_t tmp_b0 = state_b0;

        state_a0 = vsha256hq_u32(state_a0, state_a1, wk_a);
        state_b0 = vsha256hq_u32(state_b0, state_b1, wk_b);

        state_a1 = vsha256h2q_u32(state_a1, tmp_a0, wk_a);
        state_b1 = vsha256h2q_u32(state_b1, tmp_b0, wk_b);

        if (round < 12) {
            w_a[idx] = vsha256su1q_u32(
                vsha256su0q_u32(w_a[idx], w_a[(idx + 1) & 3]),
                w_a[(idx + 2) & 3], w_a[(idx + 3) & 3]);
            w_b[idx] = vsha256su1q_u32(
                vsha256su0q_u32(w_b[idx], w_b[(idx + 1) & 3]),
                w_b[(idx + 2) & 3], w_b[(idx + 3) & 3]);
        }
    }

    vst1q_u32(out_a, vaddq_u32(vld1q_u32(midstate), state_a0));
    vst1q_u32(out_a + 4, vaddq_u32(vld1q_u32(midstate + 4), state_a1));
    vst1q_u32(out_b, vaddq_u32(vld1q_u32(midstate), state_b0));
    vst1q_u32(out_b + 4, vaddq_u32(vld1q_u32(midstate + 4), state_b1));
}
#endif

void execute_max_boundary_core(const uint32_t midstate[8], const CryptoBlock* blocks_matrix, uint32_t target_mask) {
#if defined(__aarch64__)
    pin_current_thread_to_core(0);
    uint32_t out_a[8];
    uint32_t out_b[8];
    for (int i = 0; i < 16; i += 2) {
        sha256_dual_state_interleaved(midstate, &blocks_matrix[i], &blocks_matrix[i + 1], out_a, out_b);
        if ((out_a[7] & target_mask) == 0u || (out_b[7] & target_mask) == 0u) {
            break;
        }
    }
#else
    (void)midstate;
    (void)blocks_matrix;
    (void)target_mask;
#endif
}
