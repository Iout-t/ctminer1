# ctminer1

Combined `ctminer` (x86_64 AVX-512) and `core512` (ARMv8-A NEON crypto) high-throughput SHA-256 mining and verification engine.

## Features

### x86_64 AVX-512 (`ctminer`)
- SIMD-accelerated 16-lane parallel SHA-256 message schedule and compression (`src/miner_x86.cpp`).
- Native architecture tuning (`-O3 -march=native -pthread`).

### ARMv8-A NEON Crypto (`core512`)
- **Hardware-Intrinsic Bypass:** Uses ARMv8-A Crypto Extension intrinsics (`vsha256hq_u32`, `vsha256h2q_u32`, `vsha256su0q_u32`, `vsha256su1q_u32`) via `<arm_neon.h>` (`src/miner_arm.cpp`).
- **Dual-State Pipeline Interleaving:** Interleaves independent SHA-256 state pipelines to hide instruction latency and saturate execution units.
- **Bare-Metal Core Affinity:** Pins worker threads to physical cores using `pthread_setaffinity_np` to minimize cache thrashing and context-switch overhead.

## Build & Run

### x86_64 Linux
```bash
mkdir -p build && cd build
cmake -DCMAKE_BUILD_TYPE=Release .. && make -j$(nproc)
./ctminer1
```

### ARM64 Termux / Android
Using CMake:
```bash
pkg install clang cmake make
mkdir -p build && cd build
cmake -DCMAKE_BUILD_TYPE=Release .. && make -j$(nproc)
./ctminer1
```

Or directly with `clang++`:
```bash
clang++ -std=c++17 -O3 -march=armv8-a+crypto -funroll-loops -flto -pthread src/main.cpp src/miner_arm.cpp -o ctminer1
./ctminer1
```
