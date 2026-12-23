#include "miner.h"
#include <algorithm>
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <netdb.h>
#include <sstream>
#include <string>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::atomic<bool> g_running{true};

void signal_handler(int) {
    g_running.store(false);
}

struct Config {
    std::string pool = "stratum+tcp://btc.viabtc.io:3333";
    std::string user = "Harshith123.001";
    std::string pass = "123";
    unsigned int threads = std::thread::hardware_concurrency();
    bool benchmark = false;
};

struct StratumJob {
    std::string job_id;
    std::string prevhash;
    std::string coinb1;
    std::string coinb2;
    std::vector<std::string> merkle_branch;
    std::string version;
    std::string nbits;
    std::string ntime;
    bool clean_jobs = false;
    uint64_t generation = 0;
};

struct StratumState {
    std::mutex mtx;
    int sock = -1;
    std::string extranonce1;
    int extranonce2_size = 4;
    double difficulty = 1.0;
    uint32_t target_mask = 0x0000FFFFu;
    StratumJob active_job;
    bool has_job = false;
    std::atomic<int> msg_id{10};
};

inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32 - n));
}

void sha256_compress(uint32_t state[8], const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = (uint32_t(block[i * 4]) << 24) |
               (uint32_t(block[i * 4 + 1]) << 16) |
               (uint32_t(block[i * 4 + 2]) << 8) |
               uint32_t(block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    for (int i = 0; i < 64; ++i) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    state[0] += a; state[1] += b; state[2] += c; state[3] += d;
    state[4] += e; state[5] += f; state[6] += g; state[7] += h;
}

std::vector<uint8_t> sha256_raw(const uint8_t* data, size_t len) {
    uint32_t state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    std::vector<uint8_t> buf(data, data + len);
    buf.push_back(0x80);
    while ((buf.size() % 64) != 56) buf.push_back(0x00);
    uint64_t bit_len = uint64_t(len) * 8ULL;
    for (int i = 7; i >= 0; --i) buf.push_back(uint8_t((bit_len >> (i * 8)) & 0xFF));
    for (size_t i = 0; i < buf.size(); i += 64) sha256_compress(state, &buf[i]);
    std::vector<uint8_t> out(32);
    for (int i = 0; i < 8; ++i) {
        out[i * 4] = uint8_t((state[i] >> 24) & 0xFF);
        out[i * 4 + 1] = uint8_t((state[i] >> 16) & 0xFF);
        out[i * 4 + 2] = uint8_t((state[i] >> 8) & 0xFF);
        out[i * 4 + 3] = uint8_t(state[i] & 0xFF);
    }
    return out;
}

std::vector<uint8_t> double_sha256(const uint8_t* data, size_t len) {
    auto first = sha256_raw(data, len);
    return sha256_raw(first.data(), first.size());
}

std::vector<uint8_t> hex_to_bytes(const std::string& hex) {
    std::vector<uint8_t> out;
    out.reserve(hex.size() / 2);
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<uint8_t>(std::stoul(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

std::string bytes_to_hex(const uint8_t* data, size_t len) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i) oss << std::setw(2) << int(data[i]);
    return oss.str();
}

std::string uint32_to_hex_be(uint32_t v) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(8) << v;
    return oss.str();
}

bool parse_pool_url(const std::string& url, std::string& host, std::string& port) {
    std::string s = url;
    const std::string prefix = "stratum+tcp://";
    if (s.rfind(prefix, 0) == 0) s = s.substr(prefix.size());
    auto pos = s.rfind(':');
    if (pos == std::string::npos) return false;
    host = s.substr(0, pos);
    port = s.substr(pos + 1);
    return !host.empty() && !port.empty();
}

int connect_tcp(const std::string& host, const std::string& port) {
    struct addrinfo hints{}, *res = nullptr;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0) return -1;
    int sock = -1;
    for (struct addrinfo* p = res; p != nullptr; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock < 0) continue;
        if (connect(sock, p->ai_addr, p->ai_addrlen) == 0) break;
        close(sock);
        sock = -1;
    }
    freeaddrinfo(res);
    return sock;
}

bool send_line(int sock, const std::string& line) {
    std::string msg = line + "\n";
    size_t sent = 0;
    while (sent < msg.size()) {
        ssize_t n = send(sock, msg.data() + sent, msg.size() - sent, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

std::vector<std::string> extract_json_strings(const std::string& s) {
    std::vector<std::string> items;
    bool in_str = false;
    bool esc = false;
    std::string cur;
    for (char c : s) {
        if (esc) { cur.push_back(c); esc = false; continue; }
        if (c == '\\' && in_str) { esc = true; continue; }
        if (c == '"') {
            if (in_str) items.push_back(cur);
            in_str = !in_str;
            cur.clear();
        } else if (in_str) {
            cur.push_back(c);
        }
    }
    return items;
}

bool parse_notify_params(const std::string& line, StratumJob& job) {
    auto ppos = line.find("\"params\"");
    if (ppos == std::string::npos) return false;
    auto bpos = line.find('[', ppos);
    if (bpos == std::string::npos) return false;
    int depth = 0;
    bool in_str = false, esc = false;
    size_t epos = std::string::npos;
    for (size_t i = bpos; i < line.size(); ++i) {
        char c = line[i];
        if (esc) { esc = false; continue; }
        if (c == '\\' && in_str) { esc = true; continue; }
        if (c == '"') { in_str = !in_str; continue; }
        if (!in_str) {
            if (c == '[') ++depth;
            else if (c == ']' && --depth == 0) { epos = i; break; }
        }
    }
    if (epos == std::string::npos) return false;
    std::string arr = line.substr(bpos + 1, epos - bpos - 1);

    std::vector<std::string> top_elems;
    depth = 0; in_str = false; esc = false;
    size_t start = 0;
    for (size_t i = 0; i <= arr.size(); ++i) {
        if (i == arr.size() || (arr[i] == ',' && depth == 0 && !in_str)) {
            top_elems.push_back(arr.substr(start, i - start));
            start = i + 1;
            continue;
        }
        char c = arr[i];
        if (esc) { esc = false; continue; }
        if (c == '\\' && in_str) { esc = true; continue; }
        if (c == '"') in_str = !in_str;
        else if (!in_str) {
            if (c == '[' || c == '{') ++depth;
            else if (c == ']' || c == '}') --depth;
        }
    }
    if (top_elems.size() < 9) return false;
    auto unquote = [](const std::string& tok) -> std::string {
        auto s = extract_json_strings(tok);
        return s.empty() ? std::string() : s[0];
    };
    job.job_id = unquote(top_elems[0]);
    job.prevhash = unquote(top_elems[1]);
    job.coinb1 = unquote(top_elems[2]);
    job.coinb2 = unquote(top_elems[3]);
    job.merkle_branch = extract_json_strings(top_elems[4]);
    job.version = unquote(top_elems[5]);
    job.nbits = unquote(top_elems[6]);
    job.ntime = unquote(top_elems[7]);
    job.clean_jobs = (top_elems[8].find("true") != std::string::npos);
    return !job.job_id.empty();
}

void print_help(const char* prog) {
    std::cout << "Usage: " << prog << " [options]\n"
              << "  --pool <stratum+tcp://host:port>  Stratum pool URL (default: stratum+tcp://btc.viabtc.io:3333)\n"
              << "  --user <worker>                   Pool worker name (default: Harshith123.001)\n"
              << "  --pass <password>                 Pool password (default: 123)\n"
              << "  --threads <N>                     Number of worker threads\n"
              << "  --benchmark                       Run continuous multi-threaded SHA-256 benchmark\n"
              << "  --help, -h                        Show this help message\n";
}

void print_hashrate(uint64_t hashes, double secs) {
    double hps = (secs > 0.0) ? (double(hashes) / secs) : 0.0;
    std::cout << std::fixed << std::setprecision(2)
              << "[HASHRATE] " << hps << " H/s | "
              << (hps / 1e3) << " kH/s | "
              << (hps / 1e6) << " MH/s" << std::endl;
}

int run_benchmark(unsigned int num_threads) {
    std::cout << "Starting SHA-256 benchmark on " << num_threads << " thread(s)...\n";
    std::atomic<uint64_t> total_hashes{0};
    std::vector<std::thread> workers;
    for (unsigned int t = 0; t < num_threads; ++t) {
        workers.emplace_back([&, t]() {
            uint32_t midstate[8] = {
                0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
            };
            std::vector<CryptoBlock> blocks_matrix(16);
            for (uint32_t b = 0; b < 16; ++b) {
                for (uint32_t w = 0; w < 16; ++w) {
                    blocks_matrix[b].words[w] = 0x11111111u + (t * 256u + b * 16u + w);
                }
            }
            const uint32_t target_mask = 0x0000FFFFu;
            while (g_running.load()) {
                execute_max_boundary_core(midstate, blocks_matrix.data(), target_mask);
                for (uint32_t b = 0; b < 16; ++b) blocks_matrix[b].words[3] += 16u;
                total_hashes.fetch_add(16, std::memory_order_relaxed);
            }
        });
    }

    auto last_time = std::chrono::steady_clock::now();
    uint64_t last_hashes = 0;
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        auto now = std::chrono::steady_clock::now();
        uint64_t cur_hashes = total_hashes.load(std::memory_order_relaxed);
        double secs = std::chrono::duration<double>(now - last_time).count();
        print_hashrate(cur_hashes - last_hashes, secs);
        last_time = now;
        last_hashes = cur_hashes;
    }

    for (auto& w : workers) w.join();
    std::cout << "Benchmark stopped cleanly." << std::endl;
    return 0;
}

void build_header_from_job(const StratumJob& job, const std::string& extranonce1,
                           const std::string& extranonce2_hex, uint32_t nonce,
                           uint8_t header[80], uint32_t midstate[8]) {
    std::string coinbase_hex = job.coinb1 + extranonce1 + extranonce2_hex + job.coinb2;
    auto cb_bytes = hex_to_bytes(coinbase_hex);
    auto merkle_root = double_sha256(cb_bytes.data(), cb_bytes.size());
    for (const auto& branch_hex : job.merkle_branch) {
        auto branch = hex_to_bytes(branch_hex);
        std::vector<uint8_t> concat;
        concat.reserve(64);
        concat.insert(concat.end(), merkle_root.begin(), merkle_root.end());
        concat.insert(concat.end(), branch.begin(), branch.end());
        merkle_root = double_sha256(concat.data(), concat.size());
    }

    std::memset(header, 0, 80);
    auto ver = hex_to_bytes(job.version);
    for (size_t i = 0; i < 4 && i < ver.size(); ++i) header[i] = ver[3 - i];
    auto prev = hex_to_bytes(job.prevhash);
    for (size_t i = 0; i + 3 < prev.size() && i < 32; i += 4) {
        header[4 + i] = prev[i + 3];
        header[4 + i + 1] = prev[i + 2];
        header[4 + i + 2] = prev[i + 1];
        header[4 + i + 3] = prev[i];
    }
    for (size_t i = 0; i < 32 && i < merkle_root.size(); ++i) header[36 + i] = merkle_root[i];
    auto nt = hex_to_bytes(job.ntime);
    for (size_t i = 0; i < 4 && i < nt.size(); ++i) header[68 + i] = nt[3 - i];
    auto nb = hex_to_bytes(job.nbits);
    for (size_t i = 0; i < 4 && i < nb.size(); ++i) header[72 + i] = nb[3 - i];
    header[76] = uint8_t(nonce & 0xFF);
    header[77] = uint8_t((nonce >> 8) & 0xFF);
    header[78] = uint8_t((nonce >> 16) & 0xFF);
    header[79] = uint8_t((nonce >> 24) & 0xFF);

    uint32_t init_state[8] = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    sha256_compress(init_state, header);
    std::memcpy(midstate, init_state, sizeof(init_state));
}

bool meets_difficulty(const std::vector<uint8_t>& hash, double difficulty, uint32_t target_mask) {
    uint32_t tail = (uint32_t(hash[31]) << 24) | (uint32_t(hash[30]) << 16) |
                    (uint32_t(hash[29]) << 8) | uint32_t(hash[28]);
    uint32_t scaled_mask = (difficulty >= 1.0) ? static_cast<uint32_t>(target_mask / difficulty) : target_mask;
    return tail <= scaled_mask;
}

} // namespace

int main(int argc, char* argv[]) {
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    Config cfg;
    if (cfg.threads == 0) cfg.threads = 1;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help" || arg == "-h") {
            print_help(argv[0]);
            return 0;
        } else if (arg == "--benchmark") {
            cfg.benchmark = true;
        } else if (arg == "--pool" && i + 1 < argc) {
            cfg.pool = argv[++i];
        } else if (arg == "--user" && i + 1 < argc) {
            cfg.user = argv[++i];
        } else if (arg == "--pass" && i + 1 < argc) {
            cfg.pass = argv[++i];
        } else if (arg == "--threads" && i + 1 < argc) {
            cfg.threads = std::max(1, std::stoi(argv[++i]));
        } else {
            std::cerr << "Unknown argument: " << arg << "\n";
            print_help(argv[0]);
            return 1;
        }
    }

    if (cfg.benchmark) {
        return run_benchmark(cfg.threads);
    }

    std::string host, port;
    if (!parse_pool_url(cfg.pool, host, port)) {
        std::cerr << "Invalid pool URL: " << cfg.pool << std::endl;
        return 1;
    }

    StratumState state;
    state.sock = connect_tcp(host, port);
    if (state.sock < 0) {
        std::cerr << "Failed to connect to " << host << ":" << port << std::endl;
        return 1;
    }
    std::cout << "Connected to Stratum pool " << host << ":" << port << std::endl;

    {
        std::lock_guard<std::mutex> lk(state.mtx);
        send_line(state.sock, "{\"id\":1,\"method\":\"mining.subscribe\",\"params\":[\"ctminer1/1.0\"]}");
        send_line(state.sock, "{\"id\":2,\"method\":\"mining.authorize\",\"params\":[\"" + cfg.user + "\",\"" + cfg.pass + "\"]}");
    }

    std::atomic<uint64_t> total_hashes{0};

    std::thread reader([&]() {
        std::string buffer;
        char chunk[4096];
        while (g_running.load()) {
            ssize_t n = recv(state.sock, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                g_running.store(false);
                break;
            }
            buffer.append(chunk, static_cast<size_t>(n));
            size_t nl;
            while ((nl = buffer.find('\n')) != std::string::npos) {
                std::string line = buffer.substr(0, nl);
                buffer.erase(0, nl + 1);
                if (line.empty()) continue;
                std::cout << "[STRATUM] " << line << std::endl;

                if (line.find("\"id\":1") != std::string::npos || line.find("\"id\": 1") != std::string::npos) {
                    auto strs = extract_json_strings(line);
                    if (strs.size() >= 2) {
                        std::lock_guard<std::mutex> lk(state.mtx);
                        state.extranonce1 = strs[strs.size() - 1];
                    }
                } else if (line.find("\"mining.set_difficulty\"") != std::string::npos) {
                    auto p = line.find('[');
                    auto q = line.find(']', p);
                    if (p != std::string::npos && q != std::string::npos) {
                        try {
                            double diff = std::stod(line.substr(p + 1, q - p - 1));
                            std::lock_guard<std::mutex> lk(state.mtx);
                            state.difficulty = diff;
                        } catch (...) {}
                    }
                } else if (line.find("\"mining.notify\"") != std::string::npos) {
                    StratumJob job;
                    if (parse_notify_params(line, job)) {
                        std::lock_guard<std::mutex> lk(state.mtx);
                        job.generation = state.active_job.generation + 1;
                        state.active_job = job;
                        state.has_job = true;
                    }
                }
            }
        }
    });

    std::vector<std::thread> workers;
    for (unsigned int t = 0; t < cfg.threads; ++t) {
        workers.emplace_back([&, t]() {
            uint32_t extranonce2_val = t + 1;
            uint32_t nonce = t * 0x10000000u;
            uint64_t cur_gen = 0;
            StratumJob job;
            std::string en1;
            double diff = 1.0;
            uint32_t mask = 0x0000FFFFu;
            int en2_size = 4;

            while (g_running.load()) {
                {
                    std::lock_guard<std::mutex> lk(state.mtx);
                    if (!state.has_job) {
                        // wait for first job
                    } else if (state.active_job.generation != cur_gen) {
                        job = state.active_job;
                        cur_gen = job.generation;
                        en1 = state.extranonce1;
                        diff = state.difficulty;
                        mask = state.target_mask;
                        en2_size = state.extranonce2_size;
                    }
                }
                if (cur_gen == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                    continue;
                }

                std::ostringstream en2_oss;
                en2_oss << std::hex << std::setfill('0') << std::setw(en2_size * 2) << extranonce2_val;
                std::string en2_hex = en2_oss.str();

                uint8_t header[80];
                uint32_t midstate[8];
                build_header_from_job(job, en1, en2_hex, nonce, header, midstate);

                std::vector<CryptoBlock> blocks_matrix(16);
                for (uint32_t b = 0; b < 16; ++b) {
                    std::memset(blocks_matrix[b].words, 0, sizeof(blocks_matrix[b].words));
                    for (int w = 0; w < 4; ++w) {
                        blocks_matrix[b].words[w] =
                            uint32_t(header[64 + w * 4]) |
                            (uint32_t(header[64 + w * 4 + 1]) << 8) |
                            (uint32_t(header[64 + w * 4 + 2]) << 16) |
                            (uint32_t(header[64 + w * 4 + 3]) << 24);
                    }
                    blocks_matrix[b].words[3] = nonce + b;
                }

                execute_max_boundary_core(midstate, blocks_matrix.data(), mask);

                for (uint32_t b = 0; b < 16; ++b) {
                    uint32_t cand_nonce = nonce + b;
                    header[76] = uint8_t(cand_nonce & 0xFF);
                    header[77] = uint8_t((cand_nonce >> 8) & 0xFF);
                    header[78] = uint8_t((cand_nonce >> 16) & 0xFF);
                    header[79] = uint8_t((cand_nonce >> 24) & 0xFF);
                    auto hash = double_sha256(header, 80);
                    if (meets_difficulty(hash, diff, mask)) {
                        int id = state.msg_id.fetch_add(1);
                        std::ostringstream sub;
                        sub << "{\"id\":" << id << ",\"method\":\"mining.submit\",\"params\":[\""
                            << cfg.user << "\",\"" << job.job_id << "\",\""
                            << en2_hex << "\",\"" << job.ntime << "\",\""
                            << uint32_to_hex_be(cand_nonce) << "\"]}";
                        std::lock_guard<std::mutex> lk(state.mtx);
                        send_line(state.sock, sub.str());
                    }
                }

                nonce += 16;
                total_hashes.fetch_add(16, std::memory_order_relaxed);
            }
        });
    }

    auto last_time = std::chrono::steady_clock::now();
    uint64_t last_hashes = 0;
    while (g_running.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(5));
        auto now = std::chrono::steady_clock::now();
        uint64_t cur_hashes = total_hashes.load(std::memory_order_relaxed);
        double secs = std::chrono::duration<double>(now - last_time).count();
        print_hashrate(cur_hashes - last_hashes, secs);
        last_time = now;
        last_hashes = cur_hashes;
    }

    if (state.sock >= 0) {
        shutdown(state.sock, SHUT_RDWR);
        close(state.sock);
    }
    for (auto& w : workers) w.join();
    if (reader.joinable()) reader.join();
    return 0;
}
