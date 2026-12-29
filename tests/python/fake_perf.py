"""Stands in for `perf stat` where counters are not available: same control protocol and output format, invented counts."""

import os
import subprocess
import sys

args = sys.argv[1:]
split = args.index("--")
options, command = args[:split], args[split + 1:]
control, ack = next(o for o in options if o.startswith("--control=")).split(":", 1)[1].split(",")
assert "--delay=-1" in options, "counting must start disabled"
events = options[options.index("-e") + 1].split(",")
c, a = os.open(control, os.O_RDWR), os.open(ack, os.O_RDWR)
child = subprocess.Popen(command)
seen = []
for _ in range(2):
    text = b""
    while not text.endswith(b"\n"):
        text += os.read(c, 1)
    seen.append(text)
    os.write(a, b"ack\n\0")
code = child.wait()
assert seen == [b"enable\n", b"disable\n"], seen
share = os.environ.get("FAKE_SHARE", "100.00")
for i, e in enumerate(events):
    value = "<not supported>" if e == os.environ.get("FAKE_MISSING") else str((i + 1) * 1_000_000)
    print(f"{value},,{e},1000,{share},,", file=sys.stderr)
sys.exit(code)
