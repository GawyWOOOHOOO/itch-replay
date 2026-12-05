# Deterministic ITCH replay

A portable C++20 offline market-data replay engine with an original bounded binary decoder,
a limit-order book, differential validation, versioned restart, and a reproducible synthetic burst benchmark.

A [profile-guided refinement](results/refinement/README.md) compares the same fast path before and
after packing price-level keys: 23.7% median paired throughput gain across nine alternating runs.
No network feed, paid data, dependencies beyond a C++20 compiler and CMake, or trading functionality.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
ctest --test-dir build-release --output-on-failure
./build-release/itch_replay demo
./build-release/itch_replay verify fixtures/lifecycle.itch
./build-release/itch_replay snapshot fixtures/lifecycle.itch build-release/demo.snap 6
./build-release/itch_replay resume fixtures/lifecycle.itch build-release/demo.snap
./build-release/itch_replay benchmark 5 > build-release/release.csv
```

The checked-in 589-byte fixture is original synthetic data: 18 messages, four symbols, all supported
lifecycles. Generate it with `itch_replay generate FILE`; generate a larger deterministic workload with
`itch_replay generate FILE CYCLES BURST SEED`. `verify FILE [CAPACITY]` compares complete sorted order
state and affected-symbol top-of-book after every event. `replay FILE [CAPACITY]` runs the fast path.
CLI inputs are bounded to 512 MiB; live orders default to a configurable 65,536 cap.

## Protocol and semantics

The implementation follows the [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf),
sections 3, 4.3 and 4.4. Payload sizes exclude the file prefix:

| Type | Bytes | Book effect |
|---|---:|---|
| A / F | 36 / 40 | Add, without / with MPID |
| E / C | 31 / 36 | Partial or full execution; C execution price does not change resting price |
| X | 23 | Reduce displayed shares, remove at zero |
| D | 19 | Delete remaining order |
| U | 35 | Replace ID, shares and price; retain side, stock and MPID |

Integers are decoded explicitly in big-endian order; prices are uint32 ticks with four implied decimals,
and level quantities are uint64. Orders span multiple stock locate codes. This reconstructs displayed
orders and aggregate depth; it does not model matching or expose price-time queues. Tracking and match
numbers are not used; C printable status is validated but not retained. Unknown message types fail closed.
A complete unfiltered daily Nasdaq capture is therefore **not supported** by v1.

Input is repeated `[uint16 big-endian payload length][ITCH payload]`. This is an offline file convention,
not SoupBinTCP or MoldUDP64. File byte offsets, synthetic order IDs and timestamps are not feed sequence
numbers. Transport sequencing, gap detection and recovery are not implemented. Empty input is valid;
truncated prefixes/payloads, wrong lengths, invalid transitions and capacity overflow fail explicitly.
Semantic errors leave the book unchanged. IDs are checked for active duplicates, not historical reuse;
the caller must provide one coherent day/session from the start or a matching snapshot.

Snapshots store magic `ITCHSNAP`, version 1, next-frame byte offset, input size, FNV-1a input identity,
sorted orders with symbol/MPID, and a payload checksum, all explicitly serialized big-endian. Resume
checks input identity and walks framing to validate the offset before restoring. The file is bounded
to 64 MiB. Hashes detect accidental corruption, not malicious modification. Writes are not atomic or
crash-durable; this is a replay restart demonstration, not a production checkpoint service.

## Validation and measurement

The test suite includes independent golden wire bytes, every partial-frame truncation, invalid transition
atomicity, zero prices, 64-bit level quantities, capacity bounds, deterministic bytes, and snapshot
restart/corruption. A 20,000-event seeded random test compares both books against an independently
maintained shadow state after every event. Bursts also compare state and top-of-book.

```sh
cmake -S . -B build-sanitize -DCMAKE_BUILD_TYPE=Debug -DREPLAY_SANITIZERS=ON
cmake --build build-sanitize -j
ctest --test-dir build-sanitize --output-on-failure
```

Clang/GCC enable AddressSanitizer and UndefinedBehaviorSanitizer with that option; no sanitizer flags
are injected on other compilers. The validated Apple platform does not support leak sanitizer.

`ReferenceBook` is deliberately simple: an ID-ordered map and a linear scan for each top-of-book query.
`FastBook` reserves hash buckets and maintains ordered aggregate price levels, making top lookup
logarithmic in level count. This costs extra level state and work on each mutation; individual order
and level nodes still allocate. Capacity bounds live orders, not total heap bytes. Allocation failure
is fatal; semantic error guarantees do not imply recovery from `bad_alloc`.

The benchmark compares these two complete algorithms, **not an isolated hash-reservation speedup**.
It runs identical seed-42 bytes with 64- and 2,048-live-order bursts, verifies affected-symbol top after
every event before timing, warms each path once, then runs five serialized repeats in alternating order.
Throughput uses an uninstrumented loop; latency uses a separate pass with one interval per event.
Both cover frame decode + book update + affected-symbol top + checksum on preloaded bytes. Setup,
file I/O, differential checks, sample storage/sorting and formatting are excluded. Latency includes
clock-read overhead, has no arrival schedule or queueing model, and is not exchange, wire-to-book or
production latency. See [original v1 results and environment](results/README.md), [all v1 runs](results/release.csv),
and the separate [same-algorithm refinement](results/refinement/README.md).

A reproducible failure point: `itch_replay verify fixtures/lifecycle.itch 3` rejects the fourth add
with `live order capacity exceeded` (exit 1); the same fixture passes at capacity 4. There is no queue
or event-dropping overload policy: replay stops on the first error.

Only synthetic data is distributed. The [public Nasdaq directory](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/)
was checked; its multi-gigabyte daily ITCH 5.0 files are impractical for this compact release. No
third-party market data was downloaded or redistributed.
