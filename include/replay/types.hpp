#pragma once
#include <array>
#include <cstdint>
#include <stdexcept>
#include <vector>
namespace replay {
struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
struct Event {
 char type{}; uint16_t locate{}; uint64_t timestamp{}, id{}, new_id{};
 uint32_t shares{}, price{}; char side{}; std::array<char,8> stock{}; std::array<char,4> mpid{};
};
struct Order {
 uint64_t id{}; uint16_t locate{}; char side{}; uint32_t shares{}, price{};
 std::array<char,8> stock{}; std::array<char,4> mpid{};
 bool operator==(const Order&) const = default;
};
struct Top {
 uint32_t bid{}, ask{}; uint64_t bid_shares{}, ask_shares{};
 bool operator==(const Top&) const = default;
};
}
