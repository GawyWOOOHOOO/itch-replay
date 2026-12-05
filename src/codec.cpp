#include "replay/codec.hpp"
#include <algorithm>
#include <string>

namespace replay {
namespace {
size_t message_size(char type) {
    switch (type) {
    case 'A': return 36;
    case 'F': return 40;
    case 'E': return 31;
    case 'C': return 36;
    case 'X': return 23;
    case 'D': return 19;
    case 'U': return 35;
    default: throw Error("unsupported ITCH message type");
    }
}
// Called only after the complete message has passed the exact-length check.
uint64_t get(std::span<const uint8_t> bytes, size_t at, size_t count) {
    uint64_t value = 0;
    for (size_t i = 0; i < count; ++i) value = (value << 8) | bytes[at + i];
    return value;
}
void put(std::vector<uint8_t>& bytes, size_t at, size_t count, uint64_t value) {
    for (size_t i = count; i > 0; --i) {
        bytes[at + i - 1] = static_cast<uint8_t>(value & 0xff);
        value >>= 8;
    }
}
constexpr uint64_t ns_per_day = 86'400'000'000'000ULL;
}

Event decode(std::span<const uint8_t> payload) {
    if (payload.empty()) throw Error("empty ITCH payload");
    const char type = static_cast<char>(payload[0]);
    if (payload.size() != message_size(type)) throw Error("incorrect ITCH payload length");
    Event event{};
    event.type = type;
    event.locate = static_cast<uint16_t>(get(payload, 1, 2));
    // Tracking number is Nasdaq internal metadata, not a feed sequence number.
    event.timestamp = get(payload, 5, 6);
    if (event.timestamp >= ns_per_day) throw Error("timestamp outside trading day");
    event.id = get(payload, 11, 8);
    switch (type) {
    case 'A': case 'F':
        event.side = static_cast<char>(payload[19]);
        if (event.side != 'B' && event.side != 'S') throw Error("invalid buy/sell indicator");
        event.shares = static_cast<uint32_t>(get(payload, 20, 4));
        std::copy_n(payload.begin() + 24, 8, event.stock.begin());
        event.price = static_cast<uint32_t>(get(payload, 32, 4));
        if (type == 'F') std::copy_n(payload.begin() + 36, 4, event.mpid.begin());
        break;
    case 'E': case 'C': case 'X':
        event.shares = static_cast<uint32_t>(get(payload, 19, 4));
        // Match number is unused by displayed-book reconstruction.
        if (type == 'C') {
            if (payload[31] != 'Y' && payload[31] != 'N') throw Error("invalid printable indicator");
            event.price = static_cast<uint32_t>(get(payload, 32, 4));
        }
        break;
    case 'U':
        event.new_id = get(payload, 19, 8);
        event.shares = static_cast<uint32_t>(get(payload, 27, 4));
        event.price = static_cast<uint32_t>(get(payload, 31, 4));
        break;
    case 'D': break;
    }
    return event;
}

std::vector<uint8_t> encode(const Event& event) {
    const size_t size = message_size(event.type);
    if (event.timestamp >= ns_per_day) throw Error("timestamp outside trading day");
    std::vector<uint8_t> bytes(size + 2, 0);
    put(bytes, 0, 2, size);
    bytes[2] = static_cast<uint8_t>(event.type);
    put(bytes, 3, 2, event.locate);
    put(bytes, 7, 6, event.timestamp);
    put(bytes, 13, 8, event.id);
    switch (event.type) {
    case 'A': case 'F':
        bytes[21] = static_cast<uint8_t>(event.side);
        put(bytes, 22, 4, event.shares);
        std::copy(event.stock.begin(), event.stock.end(), bytes.begin() + 26);
        put(bytes, 34, 4, event.price);
        if (event.type == 'F') std::copy(event.mpid.begin(), event.mpid.end(), bytes.begin() + 38);
        break;
    case 'E': case 'C': case 'X':
        put(bytes, 21, 4, event.shares);
        // Synthetic match number: stable metadata, never a transport sequence.
        if (event.type == 'E' || event.type == 'C') put(bytes, 25, 8, event.timestamp + 1);
        if (event.type == 'C') {
            bytes[33] = 'Y';
            put(bytes, 34, 4, event.price);
        }
        break;
    case 'U':
        put(bytes, 21, 8, event.new_id);
        put(bytes, 29, 4, event.shares);
        put(bytes, 33, 4, event.price);
        break;
    case 'D': break;
    }
    return bytes;
}

Reader::Reader(std::span<const uint8_t> data, size_t offset) : data_(data), offset_(offset) {
    if (offset > data.size()) throw Error("reader offset beyond EOF");
}
bool Reader::next(Frame& frame) {
    if (offset_ == data_.size()) return false;
    if (data_.size() - offset_ < 2) throw Error("truncated length prefix at byte " + std::to_string(offset_));
    const size_t length = (static_cast<size_t>(data_[offset_]) << 8) | data_[offset_ + 1];
    if (length == 0) throw Error("zero frame length at byte " + std::to_string(offset_));
    if (length > data_.size() - offset_ - 2) throw Error("truncated payload at byte " + std::to_string(offset_));
    Event event = decode(data_.subspan(offset_ + 2, length));
    const size_t next = offset_ + 2 + length;
    frame = Frame{event, offset_, next};
    offset_ = next;
    return true;
}
}
