#include "replay/workload.hpp"
#include "replay/codec.hpp"
#include <algorithm>
#include <limits>
#include <numeric>

namespace replay {
namespace {
// Explicit SplitMix64 rather than library distributions: identical bytes across platforms.
struct Random {
    uint64_t state;
    uint64_t next() {
        uint64_t z = (state += 0x9e3779b97f4a7c15ULL);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
        return z ^ (z >> 31);
    }
};
constexpr std::array<std::array<char,8>,4> symbols{{
    {'A','L','P','H','A',' ',' ',' '}, {'B','E','T','A',' ',' ',' ',' '},
    {'G','A','M','M','A',' ',' ',' '}, {'D','E','L','T','A',' ',' ',' '}}};
}
std::vector<uint8_t> make_workload(uint64_t seed, size_t cycles, size_t burst) {
    if (burst == 0) throw Error("burst must be positive");
    if (cycles > std::numeric_limits<size_t>::max() / burst / 200)
        throw Error("workload size overflow");
    // Two IDs per initial order, spaced sparsely to disallow an ID-indexed shortcut.
    constexpr uint64_t stride = 104729;
    constexpr uint64_t first_id = 0x100000000000ULL;
    const size_t orders = cycles * burst;
    if (orders > (std::numeric_limits<uint64_t>::max() - first_id) / stride / 2)
        throw Error("workload order ID overflow");
    std::vector<uint8_t> bytes;
    bytes.reserve(orders * 200);
    std::vector<Event> active(burst);
    std::vector<size_t> permutation(burst);
    Random random{seed};
    uint64_t serial = 0;
    uint64_t timestamp = 34'200'000'000'000ULL;
    auto emit = [&](Event event) {
        event.timestamp = timestamp++;
        if (timestamp >= 86'400'000'000'000ULL) throw Error("synthetic timestamp overflow");
        auto encoded = encode(event);
        bytes.insert(bytes.end(), encoded.begin(), encoded.end());
    };
    auto shuffle = [&] {
        std::iota(permutation.begin(), permutation.end(), size_t{0});
        for (size_t n = permutation.size(); n > 1; --n)
            std::swap(permutation[n - 1], permutation[random.next() % n]);
    };
    for (size_t cycle = 0; cycle < cycles; ++cycle) {
        // Consecutive adds build pressure before mutation and drain phases.
        for (size_t i = 0; i < burst; ++i) {
            Event event{};
            event.type = (i % 2 == 0) ? 'A' : 'F';
            event.id = first_id + (++serial) * stride;
            event.locate = static_cast<uint16_t>(1 + random.next() % symbols.size());
            event.side = (random.next() & 1) ? 'B' : 'S';
            event.stock = symbols[event.locate - 1];
            event.mpid = event.type == 'F' ? std::array<char,4>{'T','E','S','T'} : std::array<char,4>{};
            event.shares = static_cast<uint32_t>(100 + random.next() % 1000);
            event.price = static_cast<uint32_t>((event.side == 'B' ? 999000 : 1001000) + random.next() % 64);
            active[i] = event;
            emit(event);
        }
        shuffle();
        for (size_t i : permutation) {
            Event event = active[i];
            event.type = (i % 2 == 0) ? 'E' : 'C';
            event.shares = static_cast<uint32_t>(1 + random.next() % (active[i].shares - 1));
            // C reports an execution price distinct from the resting price.
            event.price += 5;
            emit(event);
            active[i].shares -= event.shares;
        }
        shuffle();
        for (size_t i : permutation) {
            if (active[i].shares > 1) {
                Event event = active[i];
                event.type = 'X';
                event.shares = static_cast<uint32_t>(1 + random.next() % (active[i].shares - 1));
                emit(event);
                active[i].shares -= event.shares;
            }
            if (i % 3 == 0) {
                Event event = active[i];
                event.type = 'U';
                event.new_id = first_id + (++serial) * stride;
                event.shares = static_cast<uint32_t>(20 + random.next() % 500);
                event.price += static_cast<uint32_t>(random.next() % 32);
                emit(event);
                active[i].id = event.new_id;
                active[i].shares = event.shares;
                active[i].price = event.price;
            }
        }
        shuffle();
        for (size_t i : permutation) {
            Event event = active[i];
            event.type = i % 3 == 0 ? 'D' : (i % 3 == 1 ? 'E' : 'C');
            event.price += 5;
            emit(event);
        }
    }
    return bytes;
}
std::vector<uint8_t> tiny_fixture() { return make_workload(7, 1, 4); }
}
