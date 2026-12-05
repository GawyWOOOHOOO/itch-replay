#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
namespace replay {
// Deterministic synthetic lifecycle bursts; maximum active orders = burst.
std::vector<uint8_t> make_workload(uint64_t seed, size_t cycles, size_t burst);
std::vector<uint8_t> tiny_fixture();
}
