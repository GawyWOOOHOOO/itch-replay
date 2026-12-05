# One measured refinement: integer price-level keys

Retained optimization: [commit 9040e21](../../src/book.cpp). Baseline is commit `7b75336`,
which adds the shared measurement harness to the original fast book without changing its algorithm.
The original [v1 results](../release.csv) remain intact; this comparison is **fast path before versus
fast path after**, not another comparison against the linear-scan reference.

A 5-second macOS `sample` profile at 1ms intervals attributed 2,818 of 4,197 sampled leaf stacks
(67.1%) to `FastBook::top` and `remove_level`. Both search the ordered price-level tree. Selected raw
counts, command, environment and caveats are retained in [profile.txt](profile.txt).

The single change replaces `(uint16 locate, char side, uint32 price)` tuple keys with
`(uint64(locate) << 33) | (uint64(side == 'S') << 32) | price`. This preserves lexicographic ordering
for validated B/S sides. Tree traversal and aggregation stay the same; comparisons become unsigned
integer comparisons. Group checks prevent an empty side from borrowing another side/symbol's level.
Both key representations occupy eight bytes on this platform: **no smaller-node or allocation-saving
claim**. The bit layout is less self-describing, which is its maintainability cost; explicit helpers,
comments and boundary tests cover the invariant. Snapshot fields and wire formats are unchanged.

## Measurements

Same Apple M5, 10 CPU cores, 24 GiB RAM, macOS 26.1 (25B78), arm64, Apple Clang 17.0.0
(clang-1700.6.4.2), CMake 4.5.1. Equivalent Release flags on both revisions:
`-g -O3 -DNDEBUG -std=c++20 -arch arm64 -Wall -Wextra -Wpedantic`.
Debug symbols support profiling; sanitizers are disabled during timing.

| Metric | Tuple keys: before | Integer keys: after |
|---|---:|---:|
| Median events/s | 10,884,111 | 13,429,756 |
| Min–max events/s | 10,322,883–11,093,413 | 12,428,825–14,289,092 |
| Median run p50 / p95 / p99, ns | 83 / 125 / 167 | 83 / 125 / 125 |

Nine serialized pairs alternate before/after order; the candidate is faster in **9/9 pairs**.
Median within-pair throughput improvement is **23.7%** (range 12.2–33.6%). Each process warms up
once, then runs eight throughput passes over identical bytes, followed by one latency pass.
Throughput per row is total events divided by the sum of eight timed pass durations, not an average
of rates. The table reports medians across nine rows per variant; latency percentiles are not pooled.
All 18 rows report zero failures. [Raw timings](alternating.csv) publish input hash, event count,
pass count, order, duration, rates, percentiles and output checksum.

Input is explicitly **synthetic**: seed 42, 48 cycles, 2,048 maximum live orders, four symbols,
sparse order IDs, add bursts followed by shuffled reductions/replacements and complete drains.
There are 425,756 events and 14,100,764 bytes per pass. SHA-256:
`a6c2abad0fbdb24392d8eacfd095362523709d1bbee8fd4ee4e81aea1c083b8d`.
FNV-1a input identity is `2347304875174110571`; per-pass top-of-book checksum is
`7356350165871308454` for both revisions in every measurement.

Timing starts after book construction, bucket reservation and reader initialization. It covers
frame decoding, book update (including node allocation/deallocation), affected-symbol top-of-book,
checksum and loop bookkeeping. Disk I/O, input hashing, setup, warmup and formatting are excluded.
Each latency interval begins immediately before decode and ends after checksum; sample insertion,
sorting and loop bookkeeping are outside that interval. Clock overhead is included. The approximately
41–42ns clock quantization means the p99 difference is only one tick: throughput is the stronger
result. Single-threaded closed-loop replay has no arrival schedule, transport or queueing delay.
There was no CPU affinity, frequency lock or exclusive-host reservation. No project builds, tests
or sampling ran during the timing comparison. Background desktop activity remains a limitation.

Validation: baseline Release + ASan/UBSan suites pass (207,525 checks); candidate Release + ASan/UBSan
suites pass (207,891 checks, including 20,000 randomized differential events and snapshot restart).
New tests exercise populated locates 0, 32767/32768, 65534/65535, empty adjacent locates, both sides,
zero/maximum prices and level removal. Candidate `verify` also compares full order state and
changed-symbol top against the reference after **every one of the 425,756 measured input events**.
The sanitized probe passed on the compact fixture in both revisions. LeakSanitizer is unsupported
on this host. No new optimization iteration was needed after this result.

The public Nasdaq directory was rechecked: daily ITCH 5.0 captures are multiple gigabytes;
the smaller legacy/archive entries are not a readily usable compact supported-message capture.
No third-party data was downloaded or committed. This measurement does not establish real-market,
wire-to-book or production latency, or performance on other workloads/hardware.

## Reproduce

From the repository root, with CMake 3.20+, a C++20 compiler, Python 3, Git and tar installed:

```sh
mkdir -p build-refinement/before-src build-refinement/after-src
git archive 7b75336 | tar -x -C build-refinement/before-src
git archive 9040e21 | tar -x -C build-refinement/after-src
cmake -S build-refinement/before-src -B build-refinement/before -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g
cmake -S build-refinement/after-src -B build-refinement/after -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_FLAGS=-g
cmake --build build-refinement/before -j
cmake --build build-refinement/after -j
ctest --test-dir build-refinement/before --output-on-failure
ctest --test-dir build-refinement/after --output-on-failure
./build-refinement/before/itch_replay generate build-refinement/burst.itch 48 2048 42
./build-refinement/after/itch_replay verify build-refinement/burst.itch 2048
python3 bench/compare.py ./build-refinement/before/replay_probe ./build-refinement/after/replay_probe build-refinement/burst.itch --passes 8 --repeats 9 --capacity 2048 > build-refinement/alternating.csv
cmake -S build-refinement/after-src -B build-refinement/sanitize -DCMAKE_BUILD_TYPE=Debug -DREPLAY_SANITIZERS=ON
cmake --build build-refinement/sanitize -j
ctest --test-dir build-refinement/sanitize --output-on-failure
```

To reproduce the statistical profile on macOS, separately from benchmarking:

```sh
./build-refinement/before/replay_probe build-refinement/burst.itch 300 2048 > build-refinement/profile-run.json &
replay_profile_pid=$!
/usr/bin/sample "$replay_profile_pid" 5 1 -file build-refinement/baseline.sample.txt
wait "$replay_profile_pid"
```

Suggested resume wording:

> Profiled and optimized a C++20 ITCH replay engine by packing ordered price-level keys; improved
> synthetic replay throughput from 10.88M to 13.43M events/s (23.7% median paired gain across nine
> alternating release comparisons), with 425,756-event full-state differential validation and ASan/UBSan.
