#include "miner.h"
#include <cstdint>
#include <iostream>
#include <vector>

int main() {
    uint32_t midstate[8] = {
        0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u,
        0x55555555u, 0x66666666u, 0x77777777u, 0x88888888u
    };

    std::vector<CryptoBlock> blocks_matrix(16);
    for (uint32_t b = 0; b < 16; ++b) {
        for (uint32_t w = 0; w < 16; ++w) {
            blocks_matrix[b].words[w] = 0x11111111u + (b * 16u + w);
        }
    }

    const uint32_t target_mask = 0x0000FFFFu;
    execute_max_boundary_core(midstate, blocks_matrix.data(), target_mask);

    std::cout << "ctminer1 verification completed." << std::endl;
    return 0;
}
