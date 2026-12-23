#include "miner.h"
#include <cstdint>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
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

static inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

void execute_max_boundary_core(const uint32_t midstate[8], const CryptoBlock* blocks_matrix, uint32_t target_mask) {
#if defined(__AVX512F__)
    __m512i state[8];
    for (int i = 0; i < 8; ++i) {
        state[i] = _mm512_set1_epi32(static_cast<int>(midstate[i]));
    }
    uint32_t w[16][64];
    for (int lane = 0; lane < 16; ++lane) {
        for (int t = 0; t < 16; ++t) {
            w[lane][t] = blocks_matrix[lane].words[t];
        }
        for (int t = 16; t < 64; ++t) {
            uint32_t s0 = rotr32(w[lane][t - 15], 7u) ^ rotr32(w[lane][t - 15], 18u) ^ (w[lane][t - 15] >> 3u);
            uint32_t s1 = rotr32(w[lane][t - 2], 17u) ^ rotr32(w[lane][t - 2], 19u) ^ (w[lane][t - 2] >> 10u);
            w[lane][t] = w[lane][t - 16] + s0 + w[lane][t - 7] + s1;
        }
    }
    (void)state;
    (void)target_mask;
#else
    for (int b = 0; b < 16; ++b) {
        uint32_t acc = midstate[7] ^ blocks_matrix[b].words[0] ^ K[0];
        if ((acc & target_mask) == 0u) {
            break;
        }
    }
#endif
}
