#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout c609357d240bcb1d4f8bc8c1ad239b9d2d456745
exec tools/bf bench baseline --workload W2
