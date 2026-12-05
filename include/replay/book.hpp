#pragma once
#include "replay/types.hpp"
#include <cstddef>
#include <map>
#include <tuple>
#include <unordered_map>

namespace replay {
// Both books bound concurrently live orders. IDs are checked against live orders,
// not remembered forever; callers must supply a single coherent session.
class ReferenceBook {
public:
 explicit ReferenceBook(std::size_t capacity = 65536);
 void apply(const Event& event);
 [[nodiscard]] std::vector<Order> state() const;
 [[nodiscard]] Top top(uint16_t locate) const;
 void restore(const std::vector<Order>& orders);
 [[nodiscard]] std::size_t size() const { return orders_.size(); }
private:
 std::size_t capacity_;
 std::map<uint64_t, Order> orders_;
};

class FastBook {
public:
 explicit FastBook(std::size_t capacity = 65536);
 void apply(const Event& event);
 [[nodiscard]] std::vector<Order> state() const;
 [[nodiscard]] Top top(uint16_t locate) const;
 void restore(const std::vector<Order>& orders);
 [[nodiscard]] std::size_t size() const { return orders_.size(); }
private:
 using Level = std::tuple<uint16_t, char, uint32_t>;
 void add_level(const Order& order);
 void remove_level(const Order& order, uint32_t shares);
 std::size_t capacity_;
 std::unordered_map<uint64_t, Order> orders_;
 std::map<Level, uint64_t> levels_;
};
// Stable FNV-1a over explicitly serialized fields in ID order; diagnostic only,
// not a cryptographic checksum. Full vector comparison is the correctness oracle.
[[nodiscard]] uint64_t digest(const std::vector<Order>& orders);
}
