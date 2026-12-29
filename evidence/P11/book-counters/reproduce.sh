#!/bin/sh
# Repeats this campaign as a new run; timings vary with hardware and conditions.
set -eu
git checkout 7da2eff8f1d6c3f54ff5234223cf0af76802bcff
exec tools/bf bench counters
