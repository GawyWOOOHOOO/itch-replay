#pragma once
#include "replay/types.hpp"
#include <filesystem>
#include <span>
namespace replay {
struct Snapshot {
 uint64_t offset{}, input_size{}, input_hash{};
 std::vector<Order> orders;
};
uint64_t input_hash(std::span<const uint8_t> bytes);
void save_snapshot(const std::filesystem::path&, const Snapshot&);
Snapshot load_snapshot(const std::filesystem::path&);
}
