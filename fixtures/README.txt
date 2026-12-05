Fixtures are generated locally by tiny_fixture() / make_workload(). No third-party market data is included.
The compact fixture uses seed 7, one cycle, four simultaneous orders, all seven supported message types,
several stock locates, partial reductions, replacement and full removals. Workloads use sparse 64-bit order
references, alternating attributed/unattributed adds, seeded shuffled mutations, and consecutive add bursts.
Each cycle drains to an empty book. SplitMix64 and explicit modulo/shuffle operations make output bytes
portable and reproducible; this is synthetic validation data, not a model of real market order flow.

Framing is a 2-byte big-endian unsigned payload length (excluding the prefix), then one exact ITCH 5.0
payload. Supported types and payload lengths: A=36 F=40 E=31 C=36 X=23 D=19 U=35. Unknown types,
wrong lengths, truncated prefixes/payloads, invalid side/printable indicators and out-of-day timestamps
are rejected. Prices remain unsigned integers with four implied decimals. C's execution price is decoded
but does not reprice the resting order. Match numbers, tracking numbers and printable status are not
retained by the book; generated match numbers are deterministic synthetic metadata.

This envelope is an offline file convention, not a SoupBinTCP packet or MoldUDP64 datagram. Byte offsets
and generated timestamps/order IDs are not true feed sequence numbers. No transport gap recovery is
implemented. A restart offset must be a recorded frame boundary in the same input file.

Field source: Nasdaq TotalView-ITCH 5.0, sections 3, 4.3, 4.4:
https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf
