#include "replay/book.hpp"
#include <algorithm>
#include <limits>

namespace replay {
namespace {
constexpr uint32_t max_price = 2000000000U;
// Same lexicographic order as (locate, B-before-S, price), without tuple comparisons.
// All shifts operate on uint64_t; 16 + 1 + 32 bits fit without overflow.
uint64_t level_key(uint16_t locate, char side, uint32_t price) {
 return (uint64_t{locate} << 33) | (uint64_t{side == 'S'} << 32) | price;
}
bool level_group(uint64_t key, uint16_t locate, char side) {
 return (key >> 32) == ((uint64_t{locate} << 1) | uint64_t{side == 'S'});
}
Order added_order(const Event& e) {
 return {e.id, e.locate, e.side, e.shares, e.price, e.stock, e.mpid};
}
void validate_order(const Order& o) {
 if (o.side != 'B' && o.side != 'S') throw Error("invalid side");
 if (o.shares == 0) throw Error("zero shares");
 if (o.price > max_price) throw Error("price exceeds ITCH Price(4) range");
}
}

ReferenceBook::ReferenceBook(std::size_t capacity) : capacity_(capacity) {}
void ReferenceBook::apply(const Event& e) {
 switch (e.type) {
 case 'A': case 'F': {
  const Order o = added_order(e);
  validate_order(o);
  if (orders_.contains(e.id)) throw Error("duplicate live order ID");
  if (orders_.size() >= capacity_) throw Error("live order capacity exceeded");
  orders_.emplace(e.id, o);
  return;
 }
 case 'E': case 'C': case 'X': case 'D': case 'U': break;
 default: throw Error("unsupported book event");
 }
 const auto it = orders_.find(e.id);
 if (it == orders_.end()) throw Error("unknown order ID");
 if (it->second.locate != e.locate) throw Error("order locate mismatch");
 if (e.type == 'D') { orders_.erase(it); return; }
 if (e.type == 'U') {
  if (e.id == e.new_id || orders_.contains(e.new_id)) throw Error("duplicate replacement ID");
  Order replacement = it->second;
  replacement.id = e.new_id;
  replacement.shares = e.shares;
  replacement.price = e.price;
  validate_order(replacement);
  orders_.emplace(replacement.id, replacement);
  orders_.erase(it);
  return;
 }
 if (e.type == 'C' && e.price > max_price) throw Error("invalid execution price");
 if (e.shares == 0 || e.shares > it->second.shares) throw Error("invalid order reduction");
 it->second.shares -= e.shares;
 if (it->second.shares == 0) orders_.erase(it);
}
std::vector<Order> ReferenceBook::state() const {
 std::vector<Order> result;
 result.reserve(orders_.size());
 for (const auto& [id, order] : orders_) { (void)id; result.push_back(order); }
 return result;
}
Top ReferenceBook::top(uint16_t locate) const {
 Top result;
 bool has_bid = false, has_ask = false;
 for (const auto& [id, o] : orders_) {
  (void)id;
  if (o.locate != locate) continue;
  if (o.side == 'B') {
   if (!has_bid || o.price > result.bid) { result.bid = o.price; result.bid_shares = o.shares; has_bid = true; }
   else if (o.price == result.bid) result.bid_shares += o.shares;
  } else {
   if (!has_ask || o.price < result.ask) { result.ask = o.price; result.ask_shares = o.shares; has_ask = true; }
   else if (o.price == result.ask) result.ask_shares += o.shares;
  }
 }
 return result;
}
void ReferenceBook::restore(const std::vector<Order>& orders) {
 ReferenceBook restored(capacity_);
 for (const auto& o : orders) {
  Event e; e.type = 'F'; e.id = o.id; e.locate = o.locate; e.side = o.side;
  e.shares = o.shares; e.price = o.price; e.stock = o.stock; e.mpid = o.mpid;
  restored.apply(e);
 }
 orders_.swap(restored.orders_);
}

FastBook::FastBook(std::size_t capacity) : capacity_(capacity) {
 orders_.max_load_factor(0.7F);
 orders_.reserve(capacity);
}
void FastBook::add_level(const Order& o) {
 levels_[level_key(o.locate, o.side, o.price)] += o.shares;
}
void FastBook::remove_level(const Order& o, uint32_t shares) {
 const auto it = levels_.find(level_key(o.locate, o.side, o.price));
 it->second -= shares;
 if (it->second == 0) levels_.erase(it);
}
void FastBook::apply(const Event& e) {
 if (e.type == 'A' || e.type == 'F') {
  Order o = added_order(e);
  validate_order(o);
  if (orders_.contains(e.id)) throw Error("duplicate live order ID");
  if (orders_.size() == capacity_) throw Error("live order capacity exceeded");
  orders_.emplace(o.id, o);
  add_level(o);
  return;
 }
 if (e.type != 'E' && e.type != 'C' && e.type != 'X' && e.type != 'D' && e.type != 'U')
  throw Error("unsupported book event");
 auto it = orders_.find(e.id);
 if (it == orders_.end()) throw Error("unknown order ID");
 const Order old = it->second;
 if (old.locate != e.locate) throw Error("order locate mismatch");
 if (e.type == 'D') {
  remove_level(old, old.shares);
  orders_.erase(it);
  return;
 }
 if (e.type == 'U') {
  if (e.id == e.new_id || orders_.contains(e.new_id)) throw Error("duplicate replacement ID");
  Order replacement = old;
  replacement.id = e.new_id; replacement.price = e.price; replacement.shares = e.shares;
  validate_order(replacement);
  // Insertion can rehash if capacity is zero or load-factor policy changes;
  // never retain an unordered_map iterator across this insertion.
  orders_.emplace(replacement.id, replacement);
  add_level(replacement);
  remove_level(old, old.shares);
  orders_.erase(old.id);
  return;
 }
 if (e.type == 'C' && e.price > max_price) throw Error("invalid execution price");
 if (e.shares == 0 || e.shares > old.shares) throw Error("invalid order reduction");
 remove_level(old, e.shares);
 if (e.shares == old.shares) orders_.erase(it);
 else it->second.shares -= e.shares;
}
std::vector<Order> FastBook::state() const {
 std::vector<Order> result;
 result.reserve(orders_.size());
 for (const auto& [id, order] : orders_) { (void)id; result.push_back(order); }
 std::sort(result.begin(), result.end(), [](const Order& a, const Order& b) { return a.id < b.id; });
 return result;
}
Top FastBook::top(uint16_t locate) const {
 Top result;
 auto bid = levels_.upper_bound(level_key(locate, 'B', std::numeric_limits<uint32_t>::max()));
 if (bid != levels_.begin()) {
  --bid;
  if (level_group(bid->first, locate, 'B')) {
   result.bid = static_cast<uint32_t>(bid->first); result.bid_shares = bid->second;
  }
 }
 const auto ask = levels_.lower_bound(level_key(locate, 'S', 0));
 if (ask != levels_.end() && level_group(ask->first, locate, 'S')) {
  result.ask = static_cast<uint32_t>(ask->first); result.ask_shares = ask->second;
 }
 return result;
}
void FastBook::restore(const std::vector<Order>& orders) {
 FastBook restored(capacity_);
 for (const auto& o : orders) {
  Event e; e.type = 'F'; e.id = o.id; e.locate = o.locate; e.side = o.side;
  e.shares = o.shares; e.price = o.price; e.stock = o.stock; e.mpid = o.mpid;
  restored.apply(e);
 }
 orders_.swap(restored.orders_);
 levels_.swap(restored.levels_);
}
uint64_t digest(const std::vector<Order>& orders) {
 uint64_t value = 14695981039346656037ULL;
 const auto byte = [&value](uint8_t b) { value = (value ^ b) * 1099511628211ULL; };
 const auto integer = [&byte](uint64_t v, unsigned bytes) {
  for (unsigned i = 0; i < bytes; ++i) byte(static_cast<uint8_t>(v >> ((bytes - i - 1) * 8)));
 };
 for (const auto& o : orders) {
  integer(o.id, 8); integer(o.locate, 2); byte(static_cast<uint8_t>(o.side));
  integer(o.shares, 4); integer(o.price, 4);
  for (char c : o.stock) byte(static_cast<uint8_t>(c));
  for (char c : o.mpid) byte(static_cast<uint8_t>(c));
 }
 return value;
}
}
