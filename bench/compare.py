#!/usr/bin/env python3
"""Serialize alternating same-input runs. Both binaries must use equivalent Release flags."""
import argparse
import csv
import json
import subprocess
import sys

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('baseline')
p.add_argument('candidate')
p.add_argument('input')
p.add_argument('--passes', type=int, default=8)
p.add_argument('--repeats', type=int, default=9)
p.add_argument('--capacity', type=int, default=2048)
a = p.parse_args()
if not 3 <= a.repeats <= 100 or not 1 <= a.passes <= 1000000:
    p.error('repeats must be 3..100 and passes 1..1000000')
writer = None
identity = None
for repeat in range(1, a.repeats + 1):
    order = [('baseline', a.baseline), ('candidate', a.candidate)]
    if repeat % 2 == 0:
        order.reverse()
    for variant, binary in order:
        r = json.loads(subprocess.check_output(
            [binary, a.input, str(a.passes), str(a.capacity)], text=True))
        current = tuple(r[k] for k in ('input_hash', 'bytes', 'events_per_pass', 'passes', 'checksum'))
        if r['failures'] != 0 or (identity is not None and current != identity):
            raise RuntimeError('input/event/checksum mismatch')
        identity = current
        row = dict(variant=variant, repeat=repeat, position=order.index((variant, binary)) + 1, **r)
        if writer is None:
            writer = csv.DictWriter(sys.stdout, fieldnames=row.keys(), lineterminator="\n")
            writer.writeheader()
        writer.writerow(row)
        sys.stdout.flush()
