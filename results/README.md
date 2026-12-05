# Measured synthetic replay results

Historical v1 measurements from commit `1750ccd`, retained unchanged. The current fast path
has a separate [profile-guided before/after comparison](refinement/README.md).

Recorded December 4, 2026 on Apple M5 (10 CPU cores), 24 GiB RAM, arm64, macOS 26.1 (25B78).
Apple Clang 17.0.0 (clang-1700.6.4.2), CMake 4.5.1, Release flags:
`-O3 -DNDEBUG -std=c++20 -arch arm64 -Wall -Wextra -Wpedantic`.
One executable contains both books; all benchmark passes run serially on one thread. No affinity,
real-time scheduling, fixed frequency, or exclusive-machine reservation was used. Desktop/background
work can affect results. No builds or tests from this project ran during the recorded benchmark.

Reproduce from the repository root:

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release -j
ctest --test-dir build-release --output-on-failure
./build-release/itch_replay benchmark 5 > build-release/release.csv
```

Seed 42; the small workload has 1,000 cycles, 64 maximum live orders, and 277,855 events;
the large workload has 48 cycles, 2,048 maximum live orders, and 425,756 events. Sparse IDs,
four symbols, consecutive adds, shuffled partial execution/cancel/replace, then complete drain.
Before timing, both books agree on affected-symbol top after **all 703,611 events**, and on final
full state. The test suite separately compares full state after every one of 20,000 random events.

Both paths warm up once per workload. Five repeats alternate which implementation runs first.
Each repeat has a throughput pass without event clocks and a separate latency pass. Throughput
covers the entire in-memory loop: frame decode, apply, affected-symbol top query, and checksum.
Latency uses steady_clock from immediately before decode through checksum, excluding sample insertion
and loop bookkeeping; clock-read overhead is included. Setup, reserve, disk I/O, correctness oracle,
percentile sorting and output formatting are outside timers. Percentiles use nearest rank.

Values below are **medians of five per-run metrics**, not pooled percentiles. Throughput ranges
show the slowest and fastest runs; every raw run is retained in [release.csv](release.csv).

| Maximum live orders | Algorithm | Events/s median (min–max) | p50 ns | p95 ns | p99 ns |
|---:|---|---:|---:|---:|---:|
| 64 | Reference: map + linear top scan | 5.574M (4.742–5.722M) | 166 | 292 | 375 |
| 64 | Fast: hash + aggregate levels | 10.943M (10.937–11.132M) | 83 | 166 | 167 |
| 2,048 | Reference: map + linear top scan | 0.262M (0.254–0.264M) | 4708 | 6208 | 6750 |
| 2,048 | Fast: hash + aggregate levels | 10.262M (9.089–10.450M) | 83 | 166 | 167 |

All 20 measured rows report zero failures. Throughput and latency checksums equal the warmed
reference checksum for each workload. Timer samples show roughly 41–42 ns quantization on this
host; sub-microsecond numbers should be interpreted with that granularity and clock overhead.

The improvement comes chiefly from replacing an O(live orders) top scan with maintained price
levels. This is a whole-algorithm comparison, not a reservation ablation. The fast path pays
for extra ordered level nodes and aggregate updates; reserving hash buckets does not remove
per-order allocation. No memory footprint or isolated reservation benefit is claimed.

A concrete failure boundary is covered by tests and CLI: the compact four-live-order fixture
passes with capacity 4 and rejects its fourth add with capacity 3. Semantic rejection is atomic;
there is no silent shedding. Snapshot after event 6 resumes the remaining 12 events to the same
full final state as uninterrupted replay. The restart test also checks a nonempty
checkpoint with stock and MPID preservation.

Validation completed: 207,525 test checks in Release and ASan/UBSan builds; both CTest runs passed.
CLI checks passed for capacity failure, snapshot input mismatch, unsupported version and an
offset inside a frame (even with a valid checksum). LeakSanitizer is unsupported on this host.

These are closed-loop offline synthetic CPU processing measurements. There is no scheduled
arrival process, queue delay, network, exchange simulator, transport envelope, or real-market
representativeness claim. The fixture SHA-256 is
`f3ab8c1edba9f7beb26997736e113c2241d4a97afcbc51f51953b74142745341`.

Suggested resume wording:

> Built a C++20 ITCH 5.0 replay engine with bounded decoding, versioned snapshot restart, and
> 20,000-event randomized differential validation; verified 703,611 synthetic burst events and
> measured 10.26M events/s median in-memory decode/update/top-of-book throughput at 2,048 live
> orders (five release runs), with ASan/UBSan validation.
