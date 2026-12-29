#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout b43298ffeccc8caf6702846b60872b213d93e0e5
exec tools/bf bench io
