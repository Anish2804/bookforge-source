#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 8b83bad2f5a6a278cfa546815dd6d0110752bb0e
exec tools/bf bench baseline --workload W2
