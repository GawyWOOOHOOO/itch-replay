#pragma once
#include "replay/types.hpp"
#include <cstddef>
#include <span>

namespace replay {
// File framing: unsigned 16-bit big-endian payload length, then one ITCH message.
// This is an offline record envelope, not SoupBinTCP or MoldUDP64 sequencing.
struct Frame {
    Event event;
    size_t begin{}, next{};
};

Event decode(std::span<const uint8_t> payload);
std::vector<uint8_t> encode(const Event& event);

class Reader {
public:
    // A nonzero offset must be a previously recorded frame boundary.
    explicit Reader(std::span<const uint8_t> data, size_t offset = 0);
    // False only at clean EOF. Errors leave offset and output unchanged.
    bool next(Frame& frame);
    size_t offset() const { return offset_; }
private:
    std::span<const uint8_t> data_;
    size_t offset_;
};
}
