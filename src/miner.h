#ifndef CTMINER1_MINER_H
#define CTMINER1_MINER_H

#include <cstdint>

struct CryptoBlock {
    uint32_t words[16];
};

extern const uint32_t K[64];

void execute_max_boundary_core(const uint32_t midstate[8], const CryptoBlock* blocks_matrix, uint32_t target_mask);

#endif // CTMINER1_MINER_H
