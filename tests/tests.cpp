#include "replay/book.hpp"
#include "replay/codec.hpp"
#include "replay/snapshot.hpp"
#include "replay/workload.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace replay;
namespace {
std::size_t checks = 0;
void check(bool value, std::string_view what) {
    ++checks;
    if (!value) throw std::runtime_error(std::string(what));
}
template<class F> void rejects(F&& f, std::string_view what) {
    bool caught = false;
    try { f(); } catch (const Error&) { caught = true; }
    check(caught, what);
}
std::vector<uint8_t> hex(std::string_view s) {
    std::vector<uint8_t> out;
    int high = -1;
    for (char c : s) {
        if (c == ' ' || c == '\n') continue;
        int n = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        check(n >= 0, "valid test hex");
        if (high < 0) high = n;
        else { out.push_back(static_cast<uint8_t>((high << 4) | n)); high = -1; }
    }
    check(high < 0, "whole test hex bytes");
    return out;
}
Event add(uint64_t id, uint16_t locate = 1, char side = 'B', uint32_t shares = 100, uint32_t price = 1000000) {
    Event e{};
    e.type = 'A'; e.id = id; e.locate = locate; e.side = side;
    e.shares = shares; e.price = price; e.timestamp = 123;
    e.stock = {'T','E','S','T',' ',' ',' ',' '};
    return e;
}
Event modify(char type, uint64_t id, uint32_t shares = 0, uint16_t locate = 1) {
    Event e{}; e.type = type; e.id = id; e.shares = shares; e.locate = locate;
    return e;
}
void append(std::vector<uint8_t>& dst, const Event& e) {
    auto b = encode(e); dst.insert(dst.end(), b.begin(), b.end());
}
void same(const ReferenceBook& ref, const FastBook& fast) {
    check(ref.state() == fast.state(), "full order state differs");
    for (uint16_t loc : {uint16_t(1), uint16_t(2), uint16_t(3), uint16_t(65535)})
        check(ref.top(loc) == fast.top(loc), "top differs");
}

void golden_decoder() {
    // Independently transcribed from the published offsets; tracking bytes are deliberately nonzero.
    const std::string hdr = "1234 5678 010203040506";
    const std::string id = "0102030405060708";
    const std::string stock = "5445535420202020";
    const auto a = hex("41" + hdr + id + "42 00000064" + stock + "000f4240");
    auto e = decode(a);
    check(e.type == 'A' && e.locate == 0x1234 && e.timestamp == 0x010203040506ULL, "A header endian");
    check(e.id == 0x0102030405060708ULL && e.side == 'B' && e.shares == 100 && e.price == 1000000, "A body endian");
    check(e.stock == add(1).stock, "A symbol padding");
    const auto f = hex("46" + hdr + id + "53 000000c8" + stock + "77359400 41424344");
    e = decode(f);
    check(e.type == 'F' && e.side == 'S' && e.shares == 200 && e.price == 2000000000U, "F body");
    check(e.mpid == std::array<char,4>{'A','B','C','D'}, "F attribution");
    const auto execution = hex("45" + hdr + id + "00000019 1112131415161718");
    e = decode(execution);
    check(e.type == 'E' && e.id == 0x0102030405060708ULL && e.shares == 25, "E body");
    const auto priced = hex("43" + hdr + id + "0000001e 1112131415161718 4e 000f423f");
    e = decode(priced);
    check(e.type == 'C' && e.shares == 30, "C body");
    e = decode(hex("58" + hdr + id + "00000023"));
    check(e.type == 'X' && e.shares == 35, "X body");
    e = decode(hex("44" + hdr + id));
    check(e.type == 'D' && e.id == 0x0102030405060708ULL, "D body");
    e = decode(hex("55" + hdr + id + "f1f2f3f4f5f6f7f8 00000028 000f4241"));
    check(e.type == 'U' && e.new_id == 0xf1f2f3f4f5f6f7f8ULL && e.shares == 40 && e.price == 1000001, "U body");
    // Prefix is the local file framing, not part of the ITCH payload.
    std::vector<uint8_t> framed{0, 36}; framed.insert(framed.end(), a.begin(), a.end());
    Reader r(framed); Frame frame{};
    check(r.next(frame) && frame.begin == 0 && frame.next == 38 && r.offset() == 38, "frame offsets");
    check(frame.event.id == 0x0102030405060708ULL && !r.next(frame), "frame EOF");
    for (const auto& message : {a, f, execution, priced}) {
        for (size_t n = 0; n < message.size(); ++n)
            rejects([&]{ decode(std::span<const uint8_t>(message).first(n)); }, "short payload rejected");
        auto extra = message; extra.push_back(0);
        rejects([&]{ decode(extra); }, "long payload rejected");
    }
    auto bad_print = priced; bad_print[31] = 'Z';
    rejects([&]{ decode(bad_print); }, "C invalid printable rejected");
    auto unknown = a; unknown[0] = '?';
    rejects([&]{ decode(unknown); }, "unsupported type rejected");
}
void framing_errors() {
    const auto bytes = encode(add(1));
    for (size_t n = 1; n < bytes.size(); ++n) {
        Reader r(std::span<const uint8_t>(bytes).first(n)); Frame f{};
        rejects([&]{ r.next(f); }, "truncated frame rejected");
        check(r.offset() == 0, "reader failure leaves offset unchanged");
    }
    for (auto b : {std::vector<uint8_t>{0,0}, std::vector<uint8_t>{0,1,'A'}, std::vector<uint8_t>{255,255,'A'}}) {
        Reader r(b); Frame f{};
        rejects([&]{ r.next(f); }, "bad length rejected");
        check(r.offset() == 0, "bad length preserves offset");
    }
    rejects([&]{ Reader r(bytes, bytes.size() + 1); }, "offset past EOF rejected");
    Reader empty(std::span<const uint8_t>{}); Frame f{};
    check(!empty.next(f), "empty input EOF");
    Reader end(bytes, bytes.size()); check(!end.next(f), "exact EOF offset legal");
}
template<class Book> void book_semantics() {
    Book b(8);
    Event e = add(0xfedcba9876543210ULL); e.type = 'F'; e.mpid = {'A','B','C','D'};
    b.apply(e);
    b.apply(add(2, 1, 'B', 200));
    b.apply(add(3, 1, 'S', 50, 1000010));
    b.apply(add(4, 2, 'B', 999, 42));
    check(b.top(1) == Top{1000000,1000010,300,50}, "aggregate best prices");
    check(b.top(2) == Top{42,0,999,0}, "separate instruments");
    b.apply(modify('E', e.id, 25));
    check(b.top(1).bid_shares == 275, "partial execution");
    Event priced = modify('C', e.id, 25); priced.price = 2000000;
    b.apply(priced);
    check(b.top(1).bid == 1000000 && b.top(1).bid_shares == 250, "C decrements resting level");
    auto replace = modify('U', e.id, 80); replace.new_id = 100; replace.price = 1000005;
    b.apply(replace);
    auto states = b.state();
    auto replacement = std::find_if(states.begin(), states.end(), [](const Order& o){ return o.id == 100; });
    check(replacement != states.end() && replacement->shares == 80 && replacement->side == 'B' &&
        replacement->stock == e.stock && replacement->mpid == e.mpid, "replace retains metadata");
    check(b.top(1).bid == 1000005 && b.top(1).bid_shares == 80, "replace relocates price level");
    b.apply(modify('X', 100, 30));
    b.apply(modify('E', 100, 50));
    check(b.top(1).bid == 1000000 && b.top(1).bid_shares == 200, "full execution removes best");
    b.apply(modify('X', 2, 200));
    check(b.top(1).bid_shares == 0, "full cancellation removes order");
    b.apply(modify('D', 3));
    check(b.top(1) == Top{}, "delete removes remaining shares");
    b.apply(add(5, 1, 'B', 1, 0));
    check(b.top(1).bid_shares == 1, "zero fixed-point price supported");
    auto unchanged = [&](const Event& invalid) {
        const auto before = b.state();
        rejects([&]{ b.apply(invalid); }, "invalid transition rejected");
        check(before == b.state(), "invalid transition atomic");
    };
    unchanged(add(4));
    unchanged(modify('D', 999));
    unchanged(modify('E', 999, 1));
    unchanged(modify('C', 999, 1));
    unchanged(modify('X', 999, 1));
    unchanged(modify('X', 4, 1000, 2));
    unchanged(modify('E', 4, 0, 2));
    unchanged(modify('C', 4, 1000, 2));
    auto bad_execution = modify('C', 4, 1, 2); bad_execution.price = 2000000001U; unchanged(bad_execution);
    unchanged(modify('D', 4, 0, 1));
    unchanged(add(6, 1, '?'));
    unchanged(add(6, 1, 'B', 0));
    unchanged(add(6, 1, 'B', 1, 2000000001U));
    auto u = modify('U', 4, 10, 2); u.new_id = 5; u.price = 10; unchanged(u);
    u.new_id = 4; unchanged(u);
    u.new_id = 6; u.shares = 0; unchanged(u);
    u.shares = 1; u.price = 2000000001U; unchanged(u);
    unchanged(modify('?', 4, 1, 2));
    Book small(1); small.apply(add(1));
    const auto before = small.state();
    rejects([&]{small.apply(add(2));}, "capacity overflow rejected");
    check(small.state() == before, "capacity overflow atomic");
    auto full_replace = modify('U', 1, 30); full_replace.new_id = 2; full_replace.price = 5;
    small.apply(full_replace);
    check(small.size() == 1 && small.state()[0].id == 2, "replace at capacity");
    Book restored(8); restored.restore(b.state());
    check(restored.state() == b.state(), "restore exact metadata");
    const auto restored_before = restored.state();
    auto invalid_restore = restored_before; invalid_restore.push_back(invalid_restore.front());
    rejects([&]{restored.restore(invalid_restore);}, "duplicate restore rejected");
    check(restored.state() == restored_before, "restore failure atomic");
    invalid_restore = restored_before; invalid_restore[0].shares = 0;
    rejects([&]{restored.restore(invalid_restore);}, "invalid restored quantity rejected");
    check(restored.state() == restored_before, "invalid restore failure atomic");
    Book zero(0); rejects([&]{zero.apply(add(1));}, "zero capacity rejects add");
    check(zero.size() == 0, "zero capacity unchanged");
    Book wide(8);
    wide.apply(add(1,1,'B',0xffffffffU,42));
    wide.apply(add(2,1,'B',0xffffffffU,42));
    wide.apply(add(3,1,'S',7,0));
    wide.apply(add(4,1,'S',5,1));
    check(wide.top(1) == Top{42,0,8589934590ULL,7}, "64-bit aggregation and zero ask");
    wide.apply(modify('D',3));
    check(wide.top(1).ask == 1 && wide.top(1).ask_shares == 5, "zero ask level removed");
}
void random_differential() {
    ReferenceBook ref(512); FastBook fast(512);
    std::mt19937_64 rng(0x51eeda11ULL);
    std::vector<Order> shadow;
    uint64_t next_id = 0x8000000000000000ULL;
    for (size_t i = 0; i < 20000; ++i) {
        Event e{};
        if (shadow.empty() || (shadow.size() < 128 && rng() % 4 == 0)) {
            e = add(++next_id, static_cast<uint16_t>(1 + rng() % 3), rng() % 2 ? 'B' : 'S',
                    static_cast<uint32_t>(1 + rng() % 1000), static_cast<uint32_t>(999900 + rng() % 200));
            if (rng() % 2) { e.type = 'F'; e.mpid = {'R','N','D','M'}; }
            shadow.push_back(Order{e.id,e.locate,e.side,e.shares,e.price,e.stock,e.mpid});
        } else {
            const auto idx = static_cast<size_t>(rng() % shadow.size());
            auto& o = shadow[idx];
            const auto kind = rng() % 5;
            if (kind == 0) {
                e = modify('D', o.id, 0, o.locate);
                shadow.erase(shadow.begin() + static_cast<std::ptrdiff_t>(idx));
            } else if (kind == 1) {
                e = modify('U', o.id, static_cast<uint32_t>(1 + rng() % 1000), o.locate);
                e.new_id = ++next_id; e.price = static_cast<uint32_t>(999900 + rng() % 200);
                o.id = e.new_id; o.shares = e.shares; o.price = e.price;
            } else {
                const char type = kind == 2 ? 'E' : kind == 3 ? 'C' : 'X';
                e = modify(type, o.id, static_cast<uint32_t>(1 + rng() % o.shares), o.locate);
                e.price = 123456; // C's execution price is independent of the resting price.
                o.shares -= e.shares;
                if (!o.shares) shadow.erase(shadow.begin() + static_cast<std::ptrdiff_t>(idx));
            }
        }
        // Pass through wire framing/decoder before applying either book.
        auto wire = encode(e); Reader reader(wire); Frame frame{};
        check(reader.next(frame), "random event frame");
        ref.apply(frame.event); fast.apply(frame.event); same(ref,fast);
        auto expected = shadow;
        std::sort(expected.begin(),expected.end(),[](const Order& a,const Order& b){return a.id < b.id;});
        check(ref.state() == expected, "random state matches independent shadow");
    }
}
std::vector<Order> replay_bytes(const std::vector<uint8_t>& bytes) {
    ReferenceBook ref(4096); FastBook fast(4096); Reader r(bytes); Frame f{};
    while (r.next(f)) { ref.apply(f.event); fast.apply(f.event); same(ref,fast); }
    return fast.state();
}
void bursts_and_determinism() {
    auto a = make_workload(8128,12,128);
    check(a == make_workload(8128,12,128), "seeded byte determinism");
    check(a != make_workload(8129,12,128), "seed affects workload");
    const auto state1 = replay_bytes(a);
    const auto state2 = replay_bytes(a);
    check(state1 == state2 && digest(state1) == digest(state2), "replay deterministic");
    replay_bytes(tiny_fixture());
}
void level_key_boundaries() {
    ReferenceBook ref; FastBook fast;
    uint64_t id=1;
    const std::vector<uint16_t> populated{0,32767,32768,65534,65535};
    const std::vector<uint16_t> queries{0,1,32766,32767,32768,32769,65533,65534,65535};
    std::vector<Event> adds;
    for (auto loc:populated) {
        for (char side:{'B','S'}) {
            for (uint32_t price:{uint32_t(0),uint32_t(2000000000)}) {
                auto e=add(id++,loc,side,123,price); adds.push_back(e);
                ref.apply(e);fast.apply(e);
                for(auto q:queries)check(ref.top(q)==fast.top(q),"packed level boundary add");
            }
        }
    }
    for(auto loc:populated)check(fast.top(loc)==Top{2000000000U,0,123,123},"packed level expected top");
    for(const auto& e:adds) {
        auto d=modify('D',e.id,0,e.locate);ref.apply(d);fast.apply(d);
        for(auto q:queries)check(ref.top(q)==fast.top(q),"packed level boundary remove");
    }
    check(ref.state()==fast.state()&&fast.size()==0,"packed level complete drain");
}
struct TempFile {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("itch-replay-test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".snap");
    ~TempFile() { std::error_code ec; std::filesystem::remove(path,ec); }
};
std::vector<uint8_t> read_file(const std::filesystem::path& p) {
    std::ifstream in(p,std::ios::binary); return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
void write_file(const std::filesystem::path& p, const std::vector<uint8_t>& b) {
    std::ofstream out(p,std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));
}
void snapshot_restart() {
    // Checkpoint with outstanding attributed orders and nonzero position, not at an empty cycle boundary.
    std::vector<uint8_t> bytes;
    Event a = add(0x8000000000000001ULL); a.type='F'; a.mpid={'S','N','A','P'};
    append(bytes,a); append(bytes,add(2,2,'S',500,3000000));
    append(bytes,modify('E',a.id,25));
    Event u=modify('U',a.id,50); u.new_id=9; u.price=999999; append(bytes,u);
    append(bytes,modify('C',9,10)); append(bytes,modify('D',2,0,2));
    FastBook prefix; Reader r(bytes); Frame f{};
    for (int i=0;i<3;++i) {check(r.next(f),"checkpoint input");prefix.apply(f.event);}
    const auto checkpoint = r.offset();
    TempFile file;
    Snapshot snap{checkpoint,bytes.size(),input_hash(bytes),prefix.state()};
    save_snapshot(file.path,snap);
    auto loaded=load_snapshot(file.path);
    check(loaded.offset==checkpoint && loaded.input_size==bytes.size() && loaded.input_hash==input_hash(bytes),"snapshot identity/offset");
    check(loaded.orders==prefix.state(),"snapshot order metadata");
    FastBook resumed; resumed.restore(loaded.orders); Reader tail(bytes,loaded.offset);
    while(tail.next(f)) resumed.apply(f.event);
    check(resumed.state()==replay_bytes(bytes),"snapshot plus replay matches uninterrupted replay");
    auto other=bytes; other.back()^=1;
    check(input_hash(other)!=loaded.input_hash,"input modification detected by identity hash");
    const auto valid=read_file(file.path);
    for(size_t n : {size_t(0),size_t(1),size_t(8),valid.size()-1}) {
        write_file(file.path,std::vector<uint8_t>(valid.begin(),valid.begin()+static_cast<std::ptrdiff_t>(n)));
        rejects([&]{load_snapshot(file.path);},"truncated snapshot rejected");
    }
    auto corrupt=valid; corrupt[0]^=1; write_file(file.path,corrupt);
    rejects([&]{load_snapshot(file.path);},"bad snapshot magic rejected");
    corrupt=valid; corrupt[8]^=1; write_file(file.path,corrupt);
    rejects([&]{load_snapshot(file.path);},"bad snapshot version/checksum rejected");
    corrupt=valid; corrupt.back()^=1; write_file(file.path,corrupt);
    rejects([&]{load_snapshot(file.path);},"snapshot corruption rejected");
    corrupt=valid; corrupt.push_back(0); write_file(file.path,corrupt);
    rejects([&]{load_snapshot(file.path);},"snapshot trailing data rejected");
}
}
int main() {
    try {
        golden_decoder(); framing_errors(); book_semantics<ReferenceBook>(); book_semantics<FastBook>();
        random_differential(); bursts_and_determinism(); level_key_boundaries(); snapshot_restart();
        std::cout << "PASS " << checks << " checks; 20000 seeded random events plus burst/restart coverage\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n'; return 1;
    }
}
